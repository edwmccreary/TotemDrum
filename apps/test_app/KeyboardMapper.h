#pragma once

#include "totem/hal/SimControlSurface.h"

#include <SDL3/SDL_events.h>

namespace totem::testapp {

// Turns PC keyboard/mouse input into simulated front-panel controls, so the desktop test app
// drives exactly the same code paths as the hardware buttons and jog wheel.
//
//   Space        Play (always from the start)
//   Left Alt     Pause / resume  (hold 1 s: stop all sounds)
//   Right Ctrl   Record on/off
//   Right Alt    Undo last recording
//   1 - 8        Pad buttons (the number row)
//   Numpad 1 - 5 Function buttons F1 - F5
//   (The touch pad keys are in HardwarePanel.)
//   Mouse wheel  Jog wheel: 1 step per notch, Shift = 10 steps
class KeyboardMapper {
public:
    explicit KeyboardMapper(hal::SimControlSurface& surface) : surface_(surface) {}

    // Returns true if the event was mapped to a control.
    bool handle(const SDL_Event& event);

private:
    hal::SimControlSurface& surface_;
};

} // namespace totem::testapp
