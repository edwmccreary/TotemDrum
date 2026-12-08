#pragma once

#include "totem/hal/ControlSurface.h"

namespace totem::hal {

// The real front panel on the Raspberry Pi 5.
// Placeholder: the hardware design (GPIO buttons, I2C/SPI ADCs for knobs, sliders and pad
// pressure, LED drivers, or a co-processor MCU) has not been decided yet.
class PiControlSurface final : public ControlSurface {
public:
    PiControlSurface();
    ~PiControlSurface() override;

    std::string name() const override { return "Raspberry Pi front panel"; }
    void poll(std::vector<ControlEvent>& out) override;
    void setLed(std::uint16_t id, Rgb colour) override;
};

} // namespace totem::hal
