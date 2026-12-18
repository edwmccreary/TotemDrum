#pragma once

#include "totem/hal/TrillBar.h"

#include <chrono>
#include <string>
#include <vector>

namespace totem::hal {

// All the Trill Bars on one I2C bus: bar n is touch pad n. Sets them up, polls them, and turns
// their readings into touch events. A bar that is missing or stops answering doesn't disturb the
// others, and is picked up again when it comes back.
//
// Every call waits for the bus, so run this on its own thread.
class TrillBarArray {
public:
    using Clock = std::chrono::steady_clock;

    struct Config {
        // Touch pads 1 to 8. Each bar needs its own address, set by the solder pads on its back.
        std::vector<std::uint8_t> addresses = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27};
        TrillSettings settings;
        bool flip = false; // true if the bars are mounted the other way up
    };

    static constexpr int kMaxErrors = 5; // failed reads in a row before a bar counts as lost
    static constexpr std::chrono::seconds kRetryInterval{2};

    TrillBarArray(I2cBus& bus, const Config& config);

    // Restarts and configures every bar (about half a second). Nothing may touch the strips.
    void start(Clock::time_point now);

    // Reads every bar once and appends what changed. Call every pollInterval().
    void poll(Clock::time_point now, std::vector<ControlEvent>& out);

    // Reading more often than the bars can scan only slows them down.
    std::chrono::microseconds pollInterval() const;

    int size() const { return static_cast<int>(bars_.size()); }
    bool connected(int bar) const { return bars_[static_cast<std::size_t>(bar)].connected; }
    const std::string& error(int bar) const { return bars_[static_cast<std::size_t>(bar)].error; }

private:
    struct Bar {
        TrillBar driver;
        TouchTracker tracker;
        bool connected = false;
        int errors = 0;
        Clock::time_point nextTry{};
        std::string error;
    };

    void trySetup(Bar& bar, Clock::time_point now);

    I2cBus& bus_;
    Config config_;
    std::vector<Bar> bars_;
};

} // namespace totem::hal
