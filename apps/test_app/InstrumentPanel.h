#pragma once

#include "totem/app/DrumMachine.h"

namespace totem::testapp {

// Temporary controls for the percussion synthesizer, until the node editor for the touch display
// exists: choose each pad's sound, and change the settings and links of its instrument.
class InstrumentPanel {
public:
    void draw(app::DrumMachine& machine); // inside an ImGui window

private:
    int pad_ = 0;
};

} // namespace totem::testapp
