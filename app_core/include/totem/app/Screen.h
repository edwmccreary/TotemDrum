#pragma once

#include "totem/app/PadParameters.h"

#include <array>
#include <string>

namespace totem::app {

// What the function buttons switch between. F3 (pitch) is held; the others are toggled.
enum class FunctionMode {
    Main,
    PadControl, // F2: the 8 pads play one pad, each with its own value of a setting
    Pitch,      // F3 held: the strip sets a pad's pitch
    Edit,       // F4: the 8 pads set the settings on a page
    Sequence,   // F5: (to be designed)
};

constexpr const char* functionModeName(FunctionMode mode) {
    switch (mode) {
    case FunctionMode::Main: return "main";
    case FunctionMode::PadControl: return "pad control";
    case FunctionMode::Pitch: return "pitch";
    case FunctionMode::Edit: return "edit";
    case FunctionMode::Sequence: return "sequence";
    }
    return "";
}

// The 800 x 480 touch display, as plain data: each app draws it its own way.
inline constexpr int kScreenWidth = 800;
inline constexpr int kScreenHeight = 480;

struct ScreenView {
    FunctionMode mode = FunctionMode::Main;

    // Main: a live picture of the instrument on the pad struck last. Each app draws it with
    // InstrumentVisual, from DrumMachine::instrumentView().
    bool instrument = false;

    // Most other modes, for now: text in the middle of a black screen.
    std::string text;
    std::string hint; // smaller, under it; may be empty

    // Edit mode with a page open: a 2 x 4 grid, one cell per touch pad (pads 1-4 on top).
    bool grid = false;
    struct Cell {
        bool used = false;
        std::string name;   // may hold a line break
        float value = 0.0f; // 0..1: how much of the cell the bar fills
    };
    std::array<Cell, kParametersPerPage> cells{};
};

} // namespace totem::app
