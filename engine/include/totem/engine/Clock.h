#pragma once

#include <cstdint>

namespace totem {

enum class ClockSource : std::uint8_t {
    Internal,
    MidiExternal,
};

// Sample-accurate transport clock producing kInternalPpqn ticks per quarter note.
// Lives on the audio thread. The engine renders audio in chunks that end exactly on tick
// boundaries, so anything scheduled on a tick (sequencer steps, MIDI clock out) is sample-accurate.
class Clock {
public:
    void prepare(double sampleRate) noexcept;

    void setTempo(double bpm) noexcept;
    double tempo() const noexcept { return bpm_; }

    void setSource(ClockSource source) noexcept;
    ClockSource source() const noexcept { return source_; }

    void start() noexcept;            // from the top
    void stop() noexcept;
    void continuePlayback() noexcept; // resume from current position
    bool isRunning() const noexcept { return running_; }

    // Frames until the next tick fires: 0 means a tick is due now. Very large when stopped.
    int framesUntilNextTick() const noexcept;

    // Moves time forward by `frames` (never more than framesUntilNextTick()).
    // Returns true and sets `tickIndex` when a tick boundary is reached.
    bool advance(int frames, std::int64_t& tickIndex) noexcept;

    // External sync: call once per received MIDI clock (0xF8) with its arrival time.
    // Currently tracks tempo with a smoothed interval estimate.
    // TODO: phase-lock (PLL) to the incoming ticks so long runs don't drift.
    void onMidiClockTick(std::int64_t timestampNs) noexcept;

private:
    void updateSamplesPerTick() noexcept;

    double sampleRate_ = 48000.0;
    double bpm_ = 120.0;
    double samplesPerTick_ = 0.0;
    double samplesToNextTick_ = 0.0;
    std::int64_t nextTick_ = 0;
    bool running_ = false;
    ClockSource source_ = ClockSource::Internal;

    std::int64_t lastMidiTickNs_ = -1;
    double midiIntervalNs_ = 0.0;
};

} // namespace totem
