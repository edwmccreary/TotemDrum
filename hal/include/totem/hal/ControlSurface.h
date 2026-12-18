#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace totem::hal {

enum class ControlType : std::uint8_t {
    Button,      // value: 1 = pressed, 0 = released
    Encoder,     // value: relative steps (+/-)
    Knob,        // value: absolute 0..1
    Slider,      // value: absolute 0..1
    PadStrike,   // value: strike velocity 0..1
    PadPressure, // value: continuous pressure 0..1 while held
    PadRelease,  // value unused
    PadSide,     // value: side-to-side position, -1 = left, 0 = centre, 1 = right
    TouchDown,   // a finger touched a pad's strip: touch, value = position, size
    TouchMove,   // same, when the finger moved or its size changed
    TouchUp,     // same, at the last known position
};

struct ControlEvent {
    ControlType type{};
    std::uint16_t id = 0; // index within its type (touch pad 0..7, knob 0..n, ...)
    float value = 0.0f;

    // Touch events only. A pad's strip follows up to 5 fingers at once; each keeps its number
    // while it stays down. Position: 0 = bottom of the strip, 1 = top.
    std::uint8_t touch = 0; // finger number 0..4
    float size = 0.0f;      // contact size 0..1
};

struct Rgb {
    std::uint8_t r = 0, g = 0, b = 0;
    friend bool operator==(const Rgb&, const Rgb&) = default;
};

// The physical front panel, minus the touch screen (that belongs to the UI layer).
// Called from the control thread only.
class ControlSurface {
public:
    virtual ~ControlSurface() = default;

    virtual std::string name() const = 0;

    // Appends every input event that happened since the last call.
    virtual void poll(std::vector<ControlEvent>& out) = 0;

    virtual void setLed(std::uint16_t id, Rgb colour) = 0;
};

} // namespace totem::hal
