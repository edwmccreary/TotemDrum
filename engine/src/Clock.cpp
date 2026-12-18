#include "totem/engine/Clock.h"

#include "totem/engine/Config.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace totem {

void Clock::prepare(double sampleRate) noexcept {
    sampleRate_ = sampleRate;
    updateSamplesPerTick();
    samplesToNextTick_ = 0.0;
}

void Clock::updateSamplesPerTick() noexcept {
    samplesPerTick_ = sampleRate_ * 60.0 / (bpm_ * kInternalPpqn);
}

void Clock::setTempo(double bpm) noexcept {
    bpm = std::clamp(bpm, kMinTempo, kMaxTempo);
    if (bpm == bpm_)
        return;
    const double old = samplesPerTick_;
    bpm_ = bpm;
    updateSamplesPerTick();
    // Keep the same fractional position within the current tick.
    if (old > 0.0)
        samplesToNextTick_ *= samplesPerTick_ / old;
}

void Clock::setSource(ClockSource source) noexcept {
    source_ = source;
    lastMidiTickNs_ = -1;
    midiIntervalNs_ = 0.0;
}

void Clock::start() noexcept {
    running_ = true;
    samplesToNextTick_ = 0.0; // first tick fires immediately
}

void Clock::stop() noexcept { running_ = false; }

int Clock::framesUntilNextTick() const noexcept {
    if (!running_)
        return std::numeric_limits<int>::max();
    if (samplesToNextTick_ <= 0.0)
        return 0;
    return static_cast<int>(std::ceil(samplesToNextTick_));
}

double Clock::tickPhase() const noexcept {
    if (!running_ || samplesPerTick_ <= 0.0)
        return 0.0;
    return std::clamp(1.0 - samplesToNextTick_ / samplesPerTick_, 0.0, 1.0);
}

bool Clock::advance(int frames) noexcept {
    if (!running_)
        return false;
    samplesToNextTick_ -= frames;
    if (samplesToNextTick_ > 0.0)
        return false;
    samplesToNextTick_ += samplesPerTick_;
    return true;
}

void Clock::onMidiClockTick(std::int64_t timestampNs) noexcept {
    constexpr double kSmoothing = 0.1;
    if (lastMidiTickNs_ >= 0) {
        const double interval = static_cast<double>(timestampNs - lastMidiTickNs_);
        if (interval > 0.0 && interval < 1.0e9) { // ignore gaps > 1 s (clock paused)
            midiIntervalNs_ = midiIntervalNs_ <= 0.0 ? interval
                                                      : midiIntervalNs_ + kSmoothing * (interval - midiIntervalNs_);
            setTempo(60.0e9 / (midiIntervalNs_ * kMidiClockPpqn));
        }
    }
    lastMidiTickNs_ = timestampNs;
}

} // namespace totem
