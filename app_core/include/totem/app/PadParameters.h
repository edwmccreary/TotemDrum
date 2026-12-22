#pragma once

#include "totem/engine/PadSettings.h"
#include "totem/engine/synth/SynthPatch.h"

#include <cstddef>
#include <string>
#include <vector>

namespace totem::app {

// One setting of a pad that can be edited on the touch display (edit mode) or played across the
// pads (pad control mode).
struct PadParameter {
    std::string name; // as shown on the display, one word a line, e.g. "Head\nHigh\ndamping"
    LevelTarget target; // Kind::Pad: a pad setting (PadParam::Tune is the pitch), Kind::Node: a node setting
};

inline constexpr std::size_t kParametersPerPage = 8; // one for each touch pad

// One edit page: up to kParametersPerPage settings, and its name on the page's tab.
struct ParameterPage {
    std::string name; // e.g. "Pad", "Room", "Cymbal", "Striker\nMuting Hand"
    std::vector<PadParameter> settings;
};

// The settings of a pad, in pages of up to 8, as many pages as it takes. Page 1 ("Pad") holds the
// pad's own settings (pitch, level, pan, ...) and the Output nodes; page 2 ("Room") where it stands
// in the room (in it or dry, X, Y, Z); then come the other nodes of its instrument (patch nullptr =
// a sample pad), sound makers first. A node goes on the first page with room for all its settings
// and is never split, unless it has more than fit on a page: then it gets pages of its own
// ("Cymbal\n1/2", "Cymbal\n2/2"). A page is named after the nodes on it, one a line. When an instrument
// has two nodes of a type, the second is called "Cymbal 2" and so on, on the tabs and the settings
// alike. An Output that hears a cymbal's Tone is shown as "Tone" (Tone Level, Tone Pan).
std::vector<ParameterPage> parameterPages(const SynthPatch* patch);

// Every page in one list, for choosing one of them.
std::vector<PadParameter> allParameters(const SynthPatch* patch);

// The value of a pad setting as a number, e.g. PadParam::Gain -> settings.gain.
float padParamValue(const PadSettings& settings, PadParam param);

// Text for a value, e.g. "+3 st" or "450 ms".
std::string formatParameter(const SynthPatch* patch, const PadSettings& settings, const LevelTarget& target);

} // namespace totem::app
