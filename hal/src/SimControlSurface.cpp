#include "totem/hal/SimControlSurface.h"

namespace totem::hal {

SimControlSurface::SimControlSurface() {
    for (int pad = 0; pad < kNumTouchPads; ++pad)
        trackers_[pad] = TouchTracker(pad);
}

void SimControlSurface::setStrip(int pad, const StripFrame& frame) {
    std::lock_guard lock(mutex_);
    if (pad >= 0 && pad < kNumTouchPads)
        trackers_[pad].update(frame, pending_);
}

void SimControlSurface::poll(std::vector<ControlEvent>& out) {
    std::lock_guard lock(mutex_);
    out.insert(out.end(), pending_.begin(), pending_.end());
    pending_.clear();
}

void SimControlSurface::setLed(std::uint16_t id, Rgb colour) {
    std::lock_guard lock(mutex_);
    if (id < kMaxLeds)
        leds_[id] = colour;
}

void SimControlSurface::inject(const ControlEvent& event) {
    std::lock_guard lock(mutex_);
    pending_.push_back(event);
}

Rgb SimControlSurface::led(std::uint16_t id) const {
    std::lock_guard lock(mutex_);
    return id < kMaxLeds ? leds_[id] : Rgb{};
}

} // namespace totem::hal
