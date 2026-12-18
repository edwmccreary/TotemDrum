#pragma once

#include <chrono>

namespace totem::app {

// Detects a button held down for a given time. poll() returns true once per press, when the
// hold time is first reached.
class HoldDetector {
public:
    using Clock = std::chrono::steady_clock;

    explicit HoldDetector(Clock::duration holdTime) : holdTime_(holdTime) {}

    void press(Clock::time_point now) {
        pressedAt_ = now;
        down_ = true;
        fired_ = false;
    }
    void release() { down_ = false; }

    bool poll(Clock::time_point now) {
        if (!down_ || fired_ || now - pressedAt_ < holdTime_)
            return false;
        fired_ = true;
        return true;
    }

private:
    Clock::duration holdTime_;
    Clock::time_point pressedAt_{};
    bool down_ = false;
    bool fired_ = false;
};

} // namespace totem::app
