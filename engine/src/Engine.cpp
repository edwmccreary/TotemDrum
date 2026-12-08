#include "totem/engine/Engine.h"

#include "totem/engine/Denormals.h"

#include <algorithm>
#include <cmath>

namespace totem {

Engine::Engine() { clock_.prepare(sampleRate_); }

void Engine::prepare(double sampleRate) noexcept {
    sampleRate_ = sampleRate;
    clock_.prepare(sampleRate);
    for (auto& v : voices_)
        v.kill();
}

bool Engine::pushCommand(CommandSource source, const Command& command) noexcept {
    return commands_[static_cast<std::size_t>(source)].tryPush(command);
}

bool Engine::popEvent(EngineEvent& event) noexcept { return events_.tryPop(event); }

void Engine::postEvent(EventType type, int pad, float value, std::int64_t position) noexcept {
    EngineEvent e;
    e.type = type;
    e.pad = static_cast<std::uint8_t>(pad);
    e.value = value;
    e.position = position;
    events_.tryPush(e); // dropped if the control thread has fallen behind; never block audio
}

void Engine::process(float* outL, float* outR, int numFrames) noexcept {
    ScopedNoDenormals noDenormals;

    std::fill_n(outL, numFrames, 0.0f);
    std::fill_n(outR, numFrames, 0.0f);

    drainCommands();

    // Render in chunks that end on clock ticks so tick-driven events are sample-accurate.
    int done = 0;
    while (done < numFrames) {
        const int chunk = std::min(numFrames - done, clock_.framesUntilNextTick());
        if (chunk > 0) {
            renderVoices(outL + done, outR + done, chunk);
            done += chunk;
        }
        std::int64_t tick = 0;
        if (clock_.advance(chunk, tick))
            onTick(tick);
    }

    int active = 0;
    for (const auto& v : voices_)
        active += v.isActive() ? 1 : 0;
    activeVoices_.store(active, std::memory_order_relaxed);
    blocksProcessed_.fetch_add(1, std::memory_order_release);
}

void Engine::drainCommands() noexcept {
    Command c;
    for (auto& queue : commands_)
        while (queue.tryPop(c))
            handleCommand(c);
}

void Engine::handleCommand(const Command& c) noexcept {
    const bool padValid = c.pad < kNumPads;
    switch (c.type) {
    case CommandType::NoteOn:
        if (padValid)
            noteOn(c.pad, c.value);
        break;

    case CommandType::NoteOff:
        if (padValid && pads_[c.pad].settings.playMode == PlayMode::Gate)
            for (auto& v : voices_)
                if (v.isActive() && v.pad() == c.pad)
                    v.release();
        break;

    case CommandType::PadPressure:
        if (padValid)
            for (auto& v : voices_)
                if (v.isActive() && v.pad() == c.pad)
                    v.setPressure(c.value);
        break;

    case CommandType::AssignSample:
        if (padValid) {
            // Stop every voice still reading the old sample: after this command the audio
            // thread holds no reference to it, which is what lets SampleBank free it.
            const Sample* old = pads_[c.pad].sample;
            if (old != nullptr)
                for (auto& v : voices_)
                    if (v.sample() == old)
                        v.kill();
            pads_[c.pad].sample = c.sample;
        }
        break;

    case CommandType::SetPadParam:
        if (padValid)
            applyPadParam(pads_[c.pad].settings, c.param, c.value);
        break;

    case CommandType::SetTempo:
        if (clock_.source() == ClockSource::Internal) {
            clock_.setTempo(c.value);
            lastReportedTempo_ = clock_.tempo();
            postEvent(EventType::TempoChanged, 0, static_cast<float>(clock_.tempo()));
        }
        break;

    case CommandType::SetClockSource: clock_.setSource(c.clockSource); break;

    case CommandType::TransportStart:
        clock_.start();
        postEvent(EventType::TransportStarted);
        break;
    case CommandType::TransportStop:
        clock_.stop();
        postEvent(EventType::TransportStopped);
        break;
    case CommandType::TransportContinue:
        clock_.continuePlayback();
        postEvent(EventType::TransportStarted);
        break;

    case CommandType::MidiClockTick:
        if (clock_.source() == ClockSource::MidiExternal) {
            clock_.onMidiClockTick(c.timestampNs);
            if (std::abs(clock_.tempo() - lastReportedTempo_) >= 0.1) {
                lastReportedTempo_ = clock_.tempo();
                postEvent(EventType::TempoChanged, 0, static_cast<float>(clock_.tempo()));
            }
        }
        break;
    case CommandType::MidiStart:
        if (clock_.source() == ClockSource::MidiExternal) {
            clock_.start();
            postEvent(EventType::TransportStarted);
        }
        break;
    case CommandType::MidiStop:
        if (clock_.source() == ClockSource::MidiExternal) {
            clock_.stop();
            postEvent(EventType::TransportStopped);
        }
        break;
    case CommandType::MidiContinue:
        if (clock_.source() == ClockSource::MidiExternal) {
            clock_.continuePlayback();
            postEvent(EventType::TransportStarted);
        }
        break;

    case CommandType::AllNotesOff:
        for (auto& v : voices_)
            v.kill();
        break;
    }
}

void Engine::noteOn(int pad, float velocity) noexcept {
    const PadState& state = pads_[pad];
    if (state.sample == nullptr)
        return;

    // Choke: a pad silences every other pad in the same group (e.g. closed hat chokes open hat).
    if (const int group = state.settings.chokeGroup; group != 0)
        for (auto& v : voices_)
            if (v.isActive() && v.pad() != pad && pads_[v.pad()].settings.chokeGroup == group)
                v.release();

    Voice::StartParams p;
    p.sample = state.sample;
    p.pad = pad;
    p.velocity = velocity;
    p.settings = state.settings;
    p.outputSampleRate = sampleRate_;
    p.order = ++voiceOrder_;
    allocateVoice().start(p);

    postEvent(EventType::PadTriggered, pad, velocity);
}

Voice& Engine::allocateVoice() noexcept {
    // Prefer a free voice, then the oldest releasing voice, then the oldest voice overall.
    Voice* oldestReleasing = nullptr;
    Voice* oldest = &voices_[0];
    for (auto& v : voices_) {
        if (!v.isActive())
            return v;
        if (v.isReleasing() && (oldestReleasing == nullptr || v.order() < oldestReleasing->order()))
            oldestReleasing = &v;
        if (v.order() < oldest->order())
            oldest = &v;
    }
    Voice& victim = oldestReleasing != nullptr ? *oldestReleasing : *oldest;
    victim.kill();
    return victim;
}

void Engine::renderVoices(float* outL, float* outR, int numFrames) noexcept {
    for (auto& v : voices_)
        if (v.isActive())
            v.render(outL, outR, numFrames);
}

void Engine::onTick(std::int64_t tick) noexcept {
    // Sequencer steps and MIDI clock output will be driven from here.
    if (tick % kInternalPpqn == 0)
        postEvent(EventType::Beat, 0, 0.0f, tick / kInternalPpqn);
}

} // namespace totem
