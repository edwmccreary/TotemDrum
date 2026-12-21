#pragma once

#include "FileButtons.h"

#include "totem/app/DrumMachine.h"
#include "totem/app/Memory.h"

#include <array>

namespace totem::testapp {

// Temporary controls for the percussion synthesizer, until the node editor for the touch display
// exists: choose each pad's sound, and change the settings and links of its instrument.
class InstrumentPanel {
public:
    void draw(app::DrumMachine& machine, app::Memory& memory); // inside an ImGui window

    // How hard a mouse click on the pad strikes it: set on its instrument's Output page.
    float clickVelocity(int pad) const { return clickVelocity_[static_cast<std::size_t>(pad)]; }

private:
    int pad_ = 0;
    FileButtons presets_; // Load / Save As for instrument presets
    std::array<float, kNumPads> clickVelocity_ = [] {
        std::array<float, kNumPads> v{};
        v.fill(0.8f);
        return v;
    }();
};

} // namespace totem::testapp
