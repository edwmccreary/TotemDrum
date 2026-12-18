#include "totem/hal/TrillBarArray.h"

namespace totem::hal {

TrillBarArray::TrillBarArray(I2cBus& bus, const Config& config) : bus_(bus), config_(config) {
    int pad = 0;
    for (const std::uint8_t address : config_.addresses)
        bars_.push_back({TrillBar(bus_, address, config_.settings), TouchTracker(pad++), false, 0, {}, {}});
}

std::chrono::microseconds TrillBarArray::pollInterval() const {
    // Scan time plus the sensor's own processing, "normally below 1 ms" (datasheet 6.2.2).
    return TrillBar::scanTime(config_.settings.bits) + std::chrono::milliseconds(1);
}

void TrillBarArray::trySetup(Bar& bar, Clock::time_point now) {
    bar.connected = bar.driver.setup(bar.error);
    bar.errors = 0;
    if (bar.connected)
        bar.error.clear();
    else
        bar.nextTry = now + kRetryInterval;
}

void TrillBarArray::start(Clock::time_point now) {
    for (Bar& bar : bars_)
        bar.driver.reset(); // all at once, so we only wait for one restart
    bus_.wait(TrillBar::kResetTime);
    for (Bar& bar : bars_)
        trySetup(bar, now);
}

void TrillBarArray::poll(Clock::time_point now, std::vector<ControlEvent>& out) {
    for (Bar& bar : bars_) {
        if (!bar.connected) {
            if (now >= bar.nextTry)
                trySetup(bar, now);
            continue;
        }
        StripFrame frame;
        switch (bar.driver.read(frame)) {
        case TrillBar::ReadResult::NewFrame:
            bar.errors = 0;
            if (config_.flip)
                for (int t = 0; t < frame.count; ++t)
                    frame.touches[t].position = 1.0f - frame.touches[t].position;
            bar.tracker.update(frame, out);
            break;
        case TrillBar::ReadResult::NoNewFrame: bar.errors = 0; break;
        case TrillBar::ReadResult::NeedsSetup:
            bar.tracker.update({}, out); // lift any fingers, so no touch gets stuck
            trySetup(bar, now);
            break;
        case TrillBar::ReadResult::Error:
            if (++bar.errors >= kMaxErrors) {
                bar.tracker.update({}, out);
                bar.connected = false;
                bar.error = "stopped answering";
                bar.nextTry = now;
            }
            break;
        }
    }
}

} // namespace totem::hal
