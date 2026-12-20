#include "totem/app/TakeRecorder.h"

#include <algorithm>
#include <cmath>

namespace totem::app {

namespace {
// What a control is when its channel is empty.
float unsetValue(int control) { return control == kReleaseTimeControl ? 0.5f : 0.0f; }
} // namespace

bool TakeRecorder::writeControl(Song& song, Sequence& seq, int pad, std::int64_t tick, int control, float value) {
    Track& track = song.laneTrack(seq, kPadInstrument, pad);
    Channel* channel = track.find(ChannelKind::Control, control);
    if (channel == nullptr) {
        if (value == unsetValue(control))
            return false; // an empty channel means the same
        channel = &track.channels.emplace_back();
        channel->id = song.newId();
        channel->kind = ChannelKind::Control;
        channel->control = control;
    }
    channel->set(tick, value);
    if (const Point* next = channel->at(tick + 1); !isHandControl(control) && next != nullptr && next->value == 0.0f)
        channel->erase(tick + 1); // left by the note that ended here
    return true;
}

void TakeRecorder::writePitch(Track& track, std::int64_t start, float pitch) {
    Channel& channel = *track.find(ChannelKind::Pitch);
    if (channel.points.empty()) {
        if (pitch == kDefaultPitch)
            return; // an empty channel plays the pad's own pitch
        // A pitch holds until the next point, so the notes already there get theirs first.
        for (const Point& p : track.find(ChannelKind::Gate)->points)
            if (p.value > 0.0f)
                channel.set(p.tick, kDefaultPitch);
    }
    channel.set(start, pitch);
}

void TakeRecorder::writeNote(Song& song, Sequence& seq, int pad, std::int64_t start, std::int64_t end, float velocity,
                             float pitch) {
    Track& track = song.laneTrack(seq, kPadInstrument, pad);
    Channel& gate = *track.find(ChannelKind::Gate);
    Channel& vel = *track.find(ChannelKind::Velocity);
    Channel& pressure = *track.find(ChannelKind::Pressure);

    // The lane is monophonic: this note replaces note starts inside it.
    gate.eraseRange(start + 1, end - 1);
    vel.eraseRange(start + 1, end - 1);

    gate.set(start, 1.0f);
    vel.set(start, velocity);
    writePitch(track, start, pitch);

    // End the note, unless another note starts exactly there (that ends it anyway). Velocity
    // and pressure drop to 0 so they don't count in averages between notes.
    if (end < seq.length) {
        const Point* next = gate.at(end);
        if (next == nullptr || next->value <= 0.0f) {
            gate.set(end, 0.0f);
            vel.set(end, 0.0f);
            if (!pressure.points.empty())
                pressure.set(end, 0.0f);
            // The controls must still be there when the note ends, so they go one tick later.
            for (Channel& c : track.channels)
                if (c.kind == ChannelKind::Control && !isHandControl(c.control) && end + 1 < seq.length &&
                    c.at(end + 1) == nullptr)
                    c.set(end + 1, 0.0f);
        }
    }
}

bool TakeRecorder::apply(Song& song, const EngineEvent& e) {
    const int pad = e.pad;
    if (pad >= kNumPads)
        return false;
    Sequence* seq = song.findSequence(e.id);
    if (seq == nullptr)
        return false;
    Held& h = held_[static_cast<std::size_t>(pad)];

    switch (e.type) {
    case EventType::RecordNoteOn:
        h = Held{true, e.id, e.position, e.value, e.pitch, -1.0f, {}};
        if (e.reverse)
            return false; // written on release, when we know where (in forward time) it starts
        {
            // Forward: write the start now, so it already plays if the loop comes round while held.
            Track& track = song.laneTrack(*seq, kPadInstrument, pad);
            track.find(ChannelKind::Gate)->set(e.position, 1.0f);
            track.find(ChannelKind::Velocity)->set(e.position, e.value);
            writePitch(track, e.position, e.pitch);
        }
        return true;

    case EventType::RecordNoteOff: {
        if (!h.held || h.sequenceId != e.id)
            return false;
        h.held = false;
        std::int64_t start = 0;
        std::int64_t end = 0;
        if (!e.reverse) {
            start = h.pressTick;
            if (e.position > start)
                end = e.position;
            else if (e.position == start)
                end = start + 1;
            else
                end = seq->length; // held across the loop: runs to the end, where the loop releases it
        } else {
            end = h.pressTick + 1;
            start = e.position <= h.pressTick ? e.position : std::min(seq->loopStart, h.pressTick);
        }
        if (e.reverse)
            for (int i = 0; i < kNumPadControls; ++i)
                if (!isHandControl(kPadControls[i]))
                    writeControl(song, *seq, pad, start, kPadControls[i], h.controls[static_cast<std::size_t>(i)]);
        writeNote(song, *seq, pad, start, end, h.velocity, h.pitch);
        return true;
    }

    case EventType::RecordPressure: {
        if (!h.held || h.sequenceId != e.id || std::abs(e.value - h.lastPressure) < kPressureThreshold)
            return false;
        h.lastPressure = e.value;
        song.laneTrack(*seq, kPadInstrument, pad).find(ChannelKind::Pressure)->set(e.position, e.value);
        return true;
    }

    case EventType::RecordControl: {
        const bool hand = isHandControl(e.control);
        if (!hand && (!h.held || h.sequenceId != e.id))
            return false;
        for (int i = 0; i < kNumPadControls; ++i)
            if (kPadControls[i] == e.control)
                h.controls[static_cast<std::size_t>(i)] = e.value;
        if (e.reverse && !hand)
            return false; // written on release, like the note itself
        return writeControl(song, *seq, pad, e.position, e.control, e.value);
    }

    case EventType::RecordClearPad: {
        Track* track = seq->findTrack(kPadInstrument, pad);
        if (track == nullptr)
            return false;
        bool changed = false;
        for (Channel& c : track->channels) {
            changed |= !c.points.empty();
            c.points.clear();
        }
        return changed;
    }

    default: return false;
    }
}

} // namespace totem::app
