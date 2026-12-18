#pragma once

#include <cstdint>

namespace totem {

enum class ClockSource : std::uint8_t {
    Internal,
    MidiExternal,
};

// Sample-accurate tick generator producing kInternalPpqn ticks per quarter note.
// Lives on the audio thread. It only produces tick *timing*; the engine owns positions.
// The engine renders audio in chunks that end exactly on tick boundaries, so anything driven
// by a tick (sequencer steps, metronome, MIDI clock out) is sample-accurate.
class Clock {
public:
    void prepare(double sampleRate) noexcept;

    void setTempo(double bpm) noexcept;
    double tempo() const noexcept { return bpm_; }

    void setSource(ClockSource source) noexcept;
    ClockSource source() const noexcept { return source_; }

    // Starts ticking; the first tick fires immediately.
    void start() noexcept;
    void stop() noexcept;
    bool isRunning() const noexcept { return running_; }

    // Frames until the next tick fires: 0 means a tick is due now. Very large when stopped.
    int framesUntilNextTick() const noexcept;

    // Length of one tick in frames at the current tempo.
    double samplesPerTick() const noexcept { return samplesPerTick_; }
    // How far through the current tick we are, 0..1 (0 right after a tick fired).
    double tickPhase() const noexcept;

    // Moves time forward by `frames` (never more than framesUntilNextTick()).
    // Returns true when a tick boundary is reached.
    bool advance(int frames) noexcept;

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
    bool running_ = false;
    ClockSource source_ = ClockSource::Internal;

    std::int64_t lastMidiTickNs_ = -1;
    double midiIntervalNs_ = 0.0;
};

} // namespace totem
