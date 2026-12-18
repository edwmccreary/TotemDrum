#include "totem/engine/Sequencer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace totem {

namespace {
constexpr double kEps = 1e-6;   // ticks; absorbs floating-point error in positions
constexpr int kMaxWrapsPerAdvance = 64;
} // namespace

// --- Position mapping ---------------------------------------------------------------------------

double Sequencer::localElapsed(const CompiledSong::Seq& s, double songPos) noexcept {
    return s.anchorL + s.speed * (songPos - s.anchorSongPos);
}

Sequencer::Region Sequencer::regionOf(const CompiledSong::Seq& s, double L) noexcept {
    const auto length = static_cast<double>(s.length);
    if (L < length)
        return {0.0, length, 0, s.length};
    const auto loopLength = static_cast<double>(s.loopEnd - s.loopStart);
    const double k = std::floor((L - length) / loopLength);
    const double begin = length + k * loopLength;
    return {begin, begin + loopLength, s.loopStart, s.loopEnd};
}

double Sequencer::positionIn(const CompiledSong::Seq& s, const Region& r, double L) noexcept {
    const double progress = L - r.begin;
    return s.reverse ? static_cast<double>(r.to) - progress : static_cast<double>(r.from) + progress;
}

// --- Song changes -------------------------------------------------------------------------------

void Sequencer::setSong(CompiledSong* song) noexcept {
    CompiledSong* old = song_;
    song_ = song;

    if (song == nullptr) {
        if (old != nullptr && output_ != nullptr)
            for (const auto& ml : old->mixLanes)
                for (int n = ml.firstNote; n < ml.firstNote + ml.noteCapacity; ++n)
                    if (old->notes[static_cast<std::size_t>(n)].count > 0)
                        output_->sequencerNoteOff(ml.instrument, ml.lane, old->notes[static_cast<std::size_t>(n)].pitch);
        return;
    }

    // Sequences: keep their timing, re-anchoring any whose speed changed.
    for (auto& s : song->sequences) {
        if (old != nullptr && s.prev >= 0) {
            const auto& o = old->sequences[static_cast<std::size_t>(s.prev)];
            if (o.speed == s.speed) {
                s.anchorL = o.anchorL;
                s.anchorSongPos = o.anchorSongPos;
            } else {
                s.anchorL = localElapsed(o, songPos_);
                s.anchorSongPos = songPos_;
            }
        }
        s.L = localElapsed(s, songPos_);
    }

    // Channels: find our place in the (possibly edited) points again, without triggering.
    for (int si = 0; si < static_cast<int>(song->sequences.size()); ++si) {
        auto& s = song->sequences[static_cast<std::size_t>(si)];
        seekSequence(si, positionIn(s, regionOf(s, s.L), s.L), /*triggerGates*/ false);
    }

    // Held notes carry over; sources that are gone or muted get released.
    for (auto& ls : song->laneSources) {
        ls.dirty = ls.trigger = false;
        if (old != nullptr && ls.prev >= 0) {
            const auto& o = old->laneSources[static_cast<std::size_t>(ls.prev)];
            ls.gateOn = o.gateOn;
            ls.sounding = o.sounding;
            ls.soundingPitch = o.soundingPitch;
        }
        if (ls.gateOn && !song->sequences[static_cast<std::size_t>(ls.seq)].active) {
            ls.gateOn = false;
            ls.dirty = true;
            pending_ = true;
        }
    }

    // Rebuild the note counts from the sources that are still sounding...
    for (auto& n : song->notes)
        n = {};
    for (auto& ls : song->laneSources) {
        if (!ls.sounding)
            continue;
        const auto& ml = song->mixLanes[static_cast<std::size_t>(ls.mixLane)];
        CompiledSong::Note* slot = nullptr;
        for (int n = ml.firstNote; n < ml.firstNote + ml.noteCapacity; ++n) {
            auto& note = song->notes[static_cast<std::size_t>(n)];
            if (note.count > 0 && note.pitch == ls.soundingPitch) {
                slot = &note;
                break;
            }
            if (note.count == 0 && slot == nullptr)
                slot = &note;
        }
        if (slot != nullptr) {
            slot->pitch = ls.soundingPitch;
            ++slot->count;
        } else {
            ls.sounding = false;
        }
    }

    // ...and turn off any note that no source holds any more.
    if (old != nullptr && output_ != nullptr) {
        for (int oi = 0; oi < static_cast<int>(old->mixLanes.size()); ++oi) {
            const auto& oml = old->mixLanes[static_cast<std::size_t>(oi)];
            const CompiledSong::MixLane* nml = nullptr;
            for (const auto& m : song->mixLanes)
                if (m.prev == oi)
                    nml = &m;
            for (int n = oml.firstNote; n < oml.firstNote + oml.noteCapacity; ++n) {
                const auto& oldNote = old->notes[static_cast<std::size_t>(n)];
                if (oldNote.count == 0)
                    continue;
                bool stillHeld = false;
                if (nml != nullptr)
                    for (int k = nml->firstNote; k < nml->firstNote + nml->noteCapacity; ++k)
                        stillHeld |= song->notes[static_cast<std::size_t>(k)].count > 0 &&
                                     song->notes[static_cast<std::size_t>(k)].pitch == oldNote.pitch;
                if (!stillHeld)
                    output_->sequencerNoteOff(oml.instrument, oml.lane, oldNote.pitch);
            }
        }
    }

    // Averaged values: `value` is what the instrument last received. Recompute now if playing,
    // otherwise when playback starts.
    for (auto& slot : song->slots) {
        slot.value = old != nullptr && slot.prev >= 0 ? old->slots[static_cast<std::size_t>(slot.prev)].value : 0.0f;
        slot.dirty = true;
    }
    pending_ = true;
    if (running_)
        resolve();
}

// --- Transport ----------------------------------------------------------------------------------

void Sequencer::rewind() noexcept {
    needsSeek_ = true;
    songPos_ = 0.0;
    if (song_ != nullptr)
        for (auto& s : song_->sequences) {
            s.anchorL = s.anchorSongPos = 0.0;
            s.L = 0.0;
        }
}

void Sequencer::start(double songPos) noexcept {
    running_ = true;
    pending_ = true; // deliver anything that changed while stopped
    if (!needsSeek_) {
        resolve();
        return; // resume: advanceTo() picks up from where each sequence stopped
    }
    needsSeek_ = false;
    songPos_ = songPos;
    if (song_ == nullptr)
        return;
    for (int si = 0; si < static_cast<int>(song_->sequences.size()); ++si) {
        auto& s = song_->sequences[static_cast<std::size_t>(si)];
        s.L = localElapsed(s, songPos);
        seekSequence(si, positionIn(s, regionOf(s, s.L), s.L), /*triggerGates*/ s.active);
    }
    resolve();
}

void Sequencer::stop() noexcept {
    running_ = false;
    if (song_ == nullptr)
        return;
    for (auto& ls : song_->laneSources) {
        ls.trigger = ls.dirty = ls.gateOn = false;
        if (ls.sounding)
            releaseNote(ls);
    }
}

// --- Playback -----------------------------------------------------------------------------------

void Sequencer::advanceTo(double songPos) noexcept {
    if (!running_ || song_ == nullptr || songPos <= songPos_)
        return;
    songPos_ = songPos;
    for (int si = 0; si < static_cast<int>(song_->sequences.size()); ++si) {
        auto& s = song_->sequences[static_cast<std::size_t>(si)];
        if (s.active)
            processSequence(si, localElapsed(s, songPos));
    }
    resolve();
}

void Sequencer::processSequence(int si, double targetL) noexcept {
    auto& s = song_->sequences[static_cast<std::size_t>(si)];
    for (int wraps = 0; targetL > s.L;) {
        const Region r = regionOf(s, s.L);
        if (targetL < r.end - kEps) {
            crossPoints(si, r, positionIn(s, r, targetL));
            s.L = targetL;
            return;
        }
        // Reached the end of this pass: play what is left, release held notes and wrap.
        crossPoints(si, r, s.reverse ? static_cast<double>(r.from) : static_cast<double>(r.to));
        releaseSequenceGates(si);
        s.L = r.end;
        if (++wraps > kMaxWrapsPerAdvance) // a huge jump (e.g. very fast and very short): skip ahead
            s.L = std::max(s.L, targetL - kEps);
        const Region next = regionOf(s, s.L);
        seekSequence(si, positionIn(s, next, s.L), /*triggerGates*/ true);
    }
}

void Sequencer::crossPoints(int si, const Region& r, double pos) noexcept {
    const auto& s = song_->sequences[static_cast<std::size_t>(si)];
    for (int ci = s.firstChannel; ci < s.firstChannel + s.channelCount; ++ci) {
        auto& ch = song_->channels[static_cast<std::size_t>(ci)];
        const auto& pts = ch.points;
        const int n = static_cast<int>(pts.size());
        if (!s.reverse) {
            // Forward: a point takes effect when the playhead reaches it.
            while (ch.cursor < n && pts[static_cast<std::size_t>(ch.cursor)].tick < r.to &&
                   static_cast<double>(pts[static_cast<std::size_t>(ch.cursor)].tick) <= pos + kEps) {
                applyValue(ci, pts[static_cast<std::size_t>(ch.cursor)].value, true);
                ++ch.cursor;
            }
        } else {
            // Reverse: passing a point from above restores the value from before it.
            while (ch.cursor >= 0 && pts[static_cast<std::size_t>(ch.cursor)].tick > r.from &&
                   static_cast<double>(pts[static_cast<std::size_t>(ch.cursor)].tick) >= pos - kEps) {
                --ch.cursor;
                applyValue(ci, ch.cursor >= 0 ? pts[static_cast<std::size_t>(ch.cursor)].value : 0.0f, true);
            }
        }
    }
}

void Sequencer::seekSequence(int si, double pos, bool triggerGates) noexcept {
    const auto& s = song_->sequences[static_cast<std::size_t>(si)];
    for (int ci = s.firstChannel; ci < s.firstChannel + s.channelCount; ++ci) {
        auto& ch = song_->channels[static_cast<std::size_t>(ci)];
        const auto& pts = ch.points;
        float value = 0.0f;
        if (!s.reverse) {
            // cursor = first point after pos; value = the point at or before pos.
            const auto it = std::upper_bound(pts.begin(), pts.end(), pos + kEps,
                                             [](double p, const Point& pt) { return p < static_cast<double>(pt.tick); });
            ch.cursor = static_cast<int>(it - pts.begin());
            if (ch.cursor > 0)
                value = pts[static_cast<std::size_t>(ch.cursor - 1)].value;
        } else {
            // cursor = last point before pos; value = that point (what plays just below pos).
            const auto it = std::lower_bound(pts.begin(), pts.end(), pos - kEps,
                                             [](const Point& pt, double p) { return static_cast<double>(pt.tick) < p; });
            ch.cursor = static_cast<int>(it - pts.begin()) - 1;
            if (ch.cursor >= 0)
                value = pts[static_cast<std::size_t>(ch.cursor)].value;
        }
        applyValue(ci, value, triggerGates);
    }
}

void Sequencer::releaseSequenceGates(int si) noexcept {
    for (auto& ls : song_->laneSources)
        if (ls.seq == si && ls.gateOn) {
            ls.gateOn = false;
            ls.dirty = true;
            pending_ = true;
        }
}

void Sequencer::applyValue(int ci, float value, bool live) noexcept {
    auto& ch = song_->channels[static_cast<std::size_t>(ci)];
    const float old = ch.value;
    ch.value = value;
    switch (ch.kind) {
    case ChannelKind::Gate: {
        if (!live || ch.laneSource < 0)
            break;
        auto& ls = song_->laneSources[static_cast<std::size_t>(ch.laneSource)];
        if (ls.gate != ci)
            break;
        if (value > 0.0f) {
            ls.trigger = true; // every on-point starts a note, even if the gate was already on
            ls.gateOn = true;
        } else {
            ls.gateOn = false; // a trigger pending in this batch still plays (a very short note)
        }
        ls.dirty = true;
        pending_ = true;
        break;
    }
    case ChannelKind::Pitch: break; // read when a note starts
    default:
        if (value != old && ch.slot >= 0) {
            song_->slots[static_cast<std::size_t>(ch.slot)].dirty = true;
            pending_ = true;
        }
        break;
    }
}

// Applies everything that changed at this instant: averaged values first, then notes (so a
// note starting now uses the velocity that starts with it).
void Sequencer::resolve() noexcept {
    if (!pending_ || song_ == nullptr)
        return;
    pending_ = false;
    ++batch_;
    for (auto& slot : song_->slots)
        if (slot.dirty)
            recomputeSlot(slot, true);
    for (auto& ls : song_->laneSources) {
        if (!ls.dirty)
            continue;
        ls.dirty = false;
        if (ls.sounding && (ls.trigger || !ls.gateOn))
            releaseNote(ls);
        if (ls.trigger) {
            ls.trigger = false;
            startNote(ls);
            if (!ls.gateOn)
                releaseNote(ls);
        }
    }
}

void Sequencer::recomputeSlot(CompiledSong::Slot& slot, bool deliver) noexcept {
    slot.dirty = false;
    float sum = 0.0f;
    int count = 0;
    for (int k = slot.firstContributor; k < slot.firstContributor + slot.contributorCount; ++k) {
        const auto& ch = song_->channels[static_cast<std::size_t>(song_->contributors[static_cast<std::size_t>(k)])];
        if (ch.value != 0.0f && song_->sequences[static_cast<std::size_t>(ch.seq)].active) {
            sum += ch.value;
            ++count;
        }
    }
    const float value = count > 0 ? sum / static_cast<float>(count) : 0.0f;
    if (value == slot.value)
        return;
    slot.value = value;
    if (deliver && output_ != nullptr && slot.kind != ChannelKind::Velocity) // velocity is read at note start
        output_->sequencerValue(slot.instrument, slot.lane, slot.kind, slot.control, value);
}

void Sequencer::startNote(CompiledSong::LaneSource& ls) noexcept {
    const auto& ml = song_->mixLanes[static_cast<std::size_t>(ls.mixLane)];

    float pitch = kDefaultPitch;
    if (ls.pitch >= 0 && song_->channels[static_cast<std::size_t>(ls.pitch)].value > 0.0f)
        pitch = song_->channels[static_cast<std::size_t>(ls.pitch)].value;
    float velocity = 1.0f;
    if (ml.velocitySlot >= 0 && song_->slots[static_cast<std::size_t>(ml.velocitySlot)].value > 0.0f)
        velocity = song_->slots[static_cast<std::size_t>(ml.velocitySlot)].value;

    CompiledSong::Note* note = nullptr;
    for (int n = ml.firstNote; n < ml.firstNote + ml.noteCapacity; ++n) {
        auto& candidate = song_->notes[static_cast<std::size_t>(n)];
        if (candidate.count > 0 && candidate.pitch == pitch) {
            note = &candidate;
            break;
        }
        if (candidate.count == 0 && note == nullptr)
            note = &candidate;
    }
    if (note == nullptr)
        return; // cannot happen: one entry per source
    if (note->count == 0)
        note->pitch = pitch;
    ++note->count;
    ls.sounding = true;
    ls.soundingPitch = pitch;

    // Sequences triggering the same note at the same instant play it once.
    if (note->triggeredInBatch != batch_) {
        note->triggeredInBatch = batch_;
        if (output_ != nullptr)
            output_->sequencerNoteOn(ml.instrument, ml.lane, pitch, velocity);
    }
}

void Sequencer::releaseNote(CompiledSong::LaneSource& ls) noexcept {
    ls.sounding = false;
    const auto& ml = song_->mixLanes[static_cast<std::size_t>(ls.mixLane)];
    for (int n = ml.firstNote; n < ml.firstNote + ml.noteCapacity; ++n) {
        auto& note = song_->notes[static_cast<std::size_t>(n)];
        if (note.count > 0 && note.pitch == ls.soundingPitch) {
            if (--note.count == 0 && output_ != nullptr)
                output_->sequencerNoteOff(ml.instrument, ml.lane, note.pitch);
            return;
        }
    }
}

// --- Queries ------------------------------------------------------------------------------------

double Sequencer::ticksUntilNextEvent() const noexcept {
    double best = std::numeric_limits<double>::max();
    if (!running_ || song_ == nullptr)
        return best;
    for (const auto& s : song_->sequences) {
        if (!s.active)
            continue;
        const Region r = regionOf(s, s.L);
        const double pos = positionIn(s, r, s.L);
        double local = r.end - s.L; // to the loop boundary
        for (int ci = s.firstChannel; ci < s.firstChannel + s.channelCount; ++ci) {
            const auto& ch = song_->channels[static_cast<std::size_t>(ci)];
            if (!s.reverse) {
                if (ch.cursor < static_cast<int>(ch.points.size()) && ch.points[static_cast<std::size_t>(ch.cursor)].tick < r.to)
                    local = std::min(local, static_cast<double>(ch.points[static_cast<std::size_t>(ch.cursor)].tick) - pos);
            } else if (ch.cursor >= 0 && ch.points[static_cast<std::size_t>(ch.cursor)].tick > r.from) {
                local = std::min(local, pos - static_cast<double>(ch.points[static_cast<std::size_t>(ch.cursor)].tick));
            }
        }
        best = std::min(best, std::max(0.0, local) / s.speed);
    }
    return best;
}

bool Sequencer::recordPosition(RecordPosition& out) const noexcept {
    if (song_ == nullptr || song_->recordSequence < 0)
        return false;
    const auto& s = song_->sequences[static_cast<std::size_t>(song_->recordSequence)];
    if (!s.active)
        return false;
    const double pos = positionIn(s, regionOf(s, s.L), s.L);
    // Forward: the tick at or before the playhead. Reverse: the tick just below it.
    auto tick = s.reverse ? static_cast<std::int64_t>(std::ceil(pos - kEps)) - 1 : static_cast<std::int64_t>(std::floor(pos + kEps));
    tick = std::clamp<std::int64_t>(tick, 0, s.length - 1);
    out.sequenceId = s.id;
    out.tick = tick;
    out.reverse = s.reverse;
    return true;
}

} // namespace totem
