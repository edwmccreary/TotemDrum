#pragma once

#include "totem/app/PadParameters.h"

#include <array>
#include <string>
#include <vector>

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
// In main and edit mode it is split down the middle: the instrument on the left, the room (main)
// or the settings (edit) on the right.
inline constexpr int kSplitX = kScreenWidth / 2;
// Edit mode: the bar of page tabs across the top of the right half, and its tabs.
inline constexpr int kTabBarHeight = 64;
inline constexpr int kTabWidth = 80;
inline constexpr int kTabArrowWidth = 40; // the arrows that scroll the tabs, when they don't all fit

struct ScreenView {
    FunctionMode mode = FunctionMode::Main;

    // Main and edit: the left half is a live picture of the instrument on the pad struck last (in
    // edit mode, the pad being edited). Each app draws it with InstrumentVisual, from
    // DrumMachine::instrumentView().
    bool instrument = false;
    // Main: the right half is the room the pads are heard in, drawn with RoomVisual.
    bool room = false;

    // Other modes, for now: text in the middle of a black screen (with `instrument`, in the middle
    // of the right half).
    std::string text;
    std::string hint; // smaller, under it; may be empty

    // Edit mode with a pad chosen: a bar of tabs across the top of the right half, one for each of
    // the pad's pages (see parameterPages()); a touch on one opens its page. When there are more
    // than fit, the bar shows a few at a time, with arrows at its ends to scroll it.
    struct Tab {
        enum class Kind { Page, Back, Forward }; // Back / Forward: the arrows
        Kind kind = Kind::Page;
        int page = -1;    // Kind::Page: the page it opens
        std::string name; // Kind::Page: the page's name, may hold line breaks
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f; // where it is on the screen, in pixels
        bool open = false;   // the page shown
        bool enabled = true; // false: an arrow with no more tabs that way
    };
    std::vector<Tab> tabs;

    // Under it, the page: a 2 x 4 grid, one cell per touch pad (pads 1-4 on top), from
    // kTabBarHeight down.
    bool grid = false;
    struct Cell {
        bool used = false;
        std::string name;   // may hold a line break
        float value = 0.0f; // 0..1: how much of the cell the bar fills
    };
    std::array<Cell, kParametersPerPage> cells{};
};

} // namespace totem::app
