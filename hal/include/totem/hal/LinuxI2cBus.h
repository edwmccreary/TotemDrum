#pragma once

#include "totem/hal/I2cBus.h"

#include <string>

namespace totem::hal {

// An I2C bus on the Raspberry Pi, e.g. "/dev/i2c-1" (GPIO 2 = SDA, GPIO 3 = SCL).
class LinuxI2cBus final : public I2cBus {
public:
    LinuxI2cBus() = default;
    ~LinuxI2cBus() override;
    LinuxI2cBus(const LinuxI2cBus&) = delete;
    LinuxI2cBus& operator=(const LinuxI2cBus&) = delete;

    bool open(const std::string& device, std::string& error);

    bool write(std::uint8_t address, std::span<const std::uint8_t> data) override;
    bool read(std::uint8_t address, std::span<std::uint8_t> data) override;
    void wait(std::chrono::microseconds time) override;

private:
    bool select(std::uint8_t address);

    int file_ = -1;
    int selected_ = -1;
};

} // namespace totem::hal
