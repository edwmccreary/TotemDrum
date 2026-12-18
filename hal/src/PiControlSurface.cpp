#include "totem/hal/PiControlSurface.h"

#include <algorithm>
#include <cstdio>

namespace totem::hal {

PiControlSurface::PiControlSurface(const Config& config) : strips_(bus_, config.strips) {
    std::string error;
    if (!bus_.open(config.i2cDevice, error)) {
        std::fprintf(stderr, "Touch strips: %s (is I2C enabled in raspi-config?)\n", error.c_str());
        return;
    }
    thread_ = std::thread([this] { readStrips(); });
    // TODO: open the pad sensors, buttons and LEDs once the hardware is designed.
}

PiControlSurface::~PiControlSurface() {
    quit_ = true;
    if (thread_.joinable())
        thread_.join();
}

// Runs on thread_.
void PiControlSurface::readStrips() {
    using Clock = TrillBarArray::Clock;
    strips_.start(Clock::now());
    for (int i = 0; i < strips_.size(); ++i)
        if (!strips_.connected(i))
            std::fprintf(stderr, "Touch pad %d: %s\n", i + 1, strips_.error(i).c_str());

    std::vector<ControlEvent> events;
    auto next = Clock::now();
    while (!quit_) {
        events.clear();
        strips_.poll(Clock::now(), events);
        if (!events.empty()) {
            std::lock_guard lock(mutex_);
            pending_.insert(pending_.end(), events.begin(), events.end());
        }
        next = std::max(next + strips_.pollInterval(), Clock::now());
        std::this_thread::sleep_until(next);
    }
}

void PiControlSurface::poll(std::vector<ControlEvent>& out) {
    std::lock_guard lock(mutex_);
    out.insert(out.end(), pending_.begin(), pending_.end());
    pending_.clear();
}

void PiControlSurface::setLed(std::uint16_t /*id*/, Rgb /*colour*/) {
    // TODO: drive the LED hardware.
}

} // namespace totem::hal
