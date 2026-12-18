#pragma once

#include <chrono>
#include <cstdint>
#include <span>

namespace totem::hal {

// The two-wire bus the touch sensors are connected to. Tests provide a pretend one.
class I2cBus {
public:
    virtual ~I2cBus() = default;

    // Both return false if the device at that address didn't answer.
    virtual bool write(std::uint8_t address, std::span<const std::uint8_t> data) = 0;
    virtual bool read(std::uint8_t address, std::span<std::uint8_t> data) = 0;

    virtual void wait(std::chrono::microseconds time) = 0;
};

} // namespace totem::hal
