#pragma once

#include "totem/hal/ControlSurface.h"
#include "totem/hal/LinuxI2cBus.h"
#include "totem/hal/TrillBarArray.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace totem::hal {

// The real front panel on the Raspberry Pi 5.
// Done: the 8 Trill Bar touch strips, read on their own thread because the bus is slow.
// Still to do, once the hardware is chosen: the pads' strike, pressure and side-to-side sensors,
// the buttons, and LEDs.
class PiControlSurface final : public ControlSurface {
public:
    struct Config {
        std::string i2cDevice = "/dev/i2c-1";
        TrillBarArray::Config strips;
    };

    PiControlSurface() : PiControlSurface(Config{}) {}
    explicit PiControlSurface(const Config& config);
    ~PiControlSurface() override;

    std::string name() const override { return "Raspberry Pi front panel"; }
    void poll(std::vector<ControlEvent>& out) override;
    void setLed(std::uint16_t id, Rgb colour) override;

private:
    void readStrips();

    LinuxI2cBus bus_;
    TrillBarArray strips_;

    std::mutex mutex_; // guards pending_
    std::vector<ControlEvent> pending_;

    std::atomic<bool> quit_{false};
    std::thread thread_;
};

} // namespace totem::hal
