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
inline constexpr std::size_t kMaxParameterPages = 8; // one for each pad button

using ParameterPage = std::vector<PadParameter>; // up to kParametersPerPage

// The settings of a pad, in pages of up to 8. Page 1 holds the pad's own settings (pitch, level,
// pan, ...) and the Output nodes; page 2 where it stands in the room (in it or dry, X, Y, Z); then
// come the other nodes of its instrument (patch nullptr = a sample pad), sound makers first. A
// node's settings are never split over two pages. If the pad buttons run out before every node has
// a page, page 1's free places are used too, and then page 2's. An Output that hears a cymbal's
// Tone is shown as "Tone" (Tone Level, Tone Pan).
std::vector<ParameterPage> parameterPages(const SynthPatch* patch);

// Every page in one list, for choosing one of them.
std::vector<PadParameter> allParameters(const SynthPatch* patch);

// The value of a pad setting as a number, e.g. PadParam::Gain -> settings.gain.
float padParamValue(const PadSettings& settings, PadParam param);

// Text for a value, e.g. "+3 st" or "450 ms".
std::string formatParameter(const SynthPatch* patch, const PadSettings& settings, const LevelTarget& target);

} // namespace totem::app
