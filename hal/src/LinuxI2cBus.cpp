#include "totem/hal/LinuxI2cBus.h"

#include <cerrno>
#include <cstring>
#include <thread>

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace totem::hal {

LinuxI2cBus::~LinuxI2cBus() {
    if (file_ >= 0)
        ::close(file_);
}

bool LinuxI2cBus::open(const std::string& device, std::string& error) {
    file_ = ::open(device.c_str(), O_RDWR | O_CLOEXEC);
    if (file_ < 0) {
        error = device + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

bool LinuxI2cBus::select(std::uint8_t address) {
    if (selected_ == address)
        return true;
    if (::ioctl(file_, I2C_SLAVE, static_cast<unsigned long>(address)) < 0)
        return false;
    selected_ = address;
    return true;
}

bool LinuxI2cBus::write(std::uint8_t address, std::span<const std::uint8_t> data) {
    return select(address) && ::write(file_, data.data(), data.size()) == static_cast<ssize_t>(data.size());
}

bool LinuxI2cBus::read(std::uint8_t address, std::span<std::uint8_t> data) {
    return select(address) && ::read(file_, data.data(), data.size()) == static_cast<ssize_t>(data.size());
}

void LinuxI2cBus::wait(std::chrono::microseconds time) { std::this_thread::sleep_for(time); }

} // namespace totem::hal
