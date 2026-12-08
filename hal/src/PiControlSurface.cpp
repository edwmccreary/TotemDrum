#include "totem/hal/PiControlSurface.h"

namespace totem::hal {

PiControlSurface::PiControlSurface() {
    // TODO: open GPIO lines (libgpiod), ADC/LED buses (I2C/SPI) or the serial link to a
    // pad-scanning co-processor, once the hardware is designed.
}

PiControlSurface::~PiControlSurface() = default;

void PiControlSurface::poll(std::vector<ControlEvent>& /*out*/) {
    // TODO: read button edges, encoder steps, knob/slider positions and pad pressure.
}

void PiControlSurface::setLed(std::uint16_t /*id*/, Rgb /*colour*/) {
    // TODO: drive the LED hardware.
}

} // namespace totem::hal
