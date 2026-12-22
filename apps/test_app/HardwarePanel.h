#pragma once

#include "totem/app/DrumMachine.h"
#include "totem/app/InstrumentVisual.h"
#include "totem/app/RoomVisual.h"
#include "totem/hal/PanelLayout.h"
#include "totem/hal/SimControlSurface.h"

#include <SDL3/SDL_events.h>
#include <imgui.h>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>

namespace totem::testapp {

// The window that represents the drum machine's front panel, drawn to scale and played with the
// mouse and keyboard. It only sends simulated hardware events, exactly like the real panel would.
//
//   Touch pad, click        strike (see setVelocity), and a finger on the touch strip
//   Touch pad, hold         pressure rises from 0 to full
//   Touch pad, drag up/down the finger slides along the strip
//   Touch pad, drag sideways the pad moves side to side (springs back when let go)
//   Touch pad, right-click  puts a resting finger there, or takes it away again
//   Buttons                 pressed while the mouse button is down; right-click holds one down
//                           until the next right-click
//   Keys (kPadKeys)         one finger each, at the top, middle or bottom of a strip: like a click
//                           there. Keys and the mouse together play several fingers at once.
class HardwarePanel {
public:
    // Size of the panel drawing, in millimetres.
    static constexpr float kWidth = 256.0f;
    static constexpr float kHeight = 264.0f;

    explicit HardwarePanel(hal::SimControlSurface& surface) : surface_(surface) {}

    // Fits the panel into a window of this size. Call it whenever the size may have changed.
    void setWindowSize(float width, float height);

    // Mouse input, straight from SDL rather than once per drawn frame, to keep the delay short.
    // Pass only this window's events.
    void handle(const SDL_Event& event);

    // Call often: raises the pressure of a held pad.
    void update(Uint64 nowNs);

    // A key of kPadKeys, from either window. Returns true if it was one.
    bool handleKey(const SDL_Event& event);

    void setVelocity(int pad, float velocity) { velocity_[static_cast<std::size_t>(pad)] = velocity; } // of a click on it

    void draw(ImDrawList& out, const app::DrumMachine& machine) const;
    // The 800 x 480 touch display, drawn into the rectangle from `origin` to `end` (pixels).
    void drawScreen(ImDrawList& out, const app::DrumMachine& machine, ImVec2 origin, ImVec2 end) const;

    // The touch display can have a window of its own (see main.cpp). While it has, the panel
    // leaves its display area blank; otherwise it draws the screen there, and a click on it is a
    // touch on the screen (takeScreenTouch(), in screen pixels). A click that touches nothing
    // there asks for the window again.
    void setScreenInOwnWindow(bool own) { screenInOwnWindow_ = own; }
    std::optional<ImVec2> takeScreenTouch() { return std::exchange(screenTouch_, std::nullopt); }
    // Where the display is in this window, in pixels: x, y, width, height.
    ImVec4 displayRect() const;

private:
    enum class Grab { None, Pad, Button };

    void fingerDown(int pad); // a new finger strikes the pad
    void fingerUp(int pad);   // the pad is let go when its last finger lifts
    void releaseKeys();
    void press(ImVec2 mm);
    void drag(ImVec2 mm);
    void release();
    void setFinger(float yMm);
    void clearFinger();
    void sendStrip(int pad);
    void toggleRest(ImVec2 mm);
    int buttonAt(ImVec2 mm) const; // its id, or -1

    ImVec2 toMm(float x, float y) const { return {(x - originX_) / scale_, (y - originY_) / scale_}; }
    ImVec2 toPixels(float xMm, float yMm) const { return {originX_ + xMm * scale_, originY_ + yMm * scale_}; }

    hal::SimControlSurface& surface_;
    float scale_ = 1.0f; // pixels per millimetre
    float originX_ = 0.0f;
    float originY_ = 0.0f;

    std::array<float, kNumPads> velocity_ = [] {
        std::array<float, kNumPads> v{};
        v.fill(0.8f);
        return v;
    }();

    // Fingers per pad: the mouse's, the resting one and one per key. Below 0 = not there.
    struct Fingers {
        float mouse = -1.0f;
        float resting = -1.0f;
        std::array<float, 3> keys{-1.0f, -1.0f, -1.0f}; // top, middle, bottom
        int pressing = 0;     // fingers that struck and are still down
        Uint64 pressTime = 0; // when the first of them struck
        float pressure = 0.0f;
    };
    std::array<Fingers, hal::kNumTouchPads> fingers_{};
    int latchedButton_ = -1;
    bool screenInOwnWindow_ = false;
    std::optional<ImVec2> screenTouch_;

    // What the mouse is holding down.
    Grab grab_ = Grab::None;
    int pad_ = 0;                 // when grab_ == Pad
    std::uint16_t button_ = 0;    // when grab_ == Button
    float pressX_ = 0.0f;         // mm
    float side_ = 0.0f;
    bool shaking_ = false; // Shift held when the pad was grabbed: moved side to side, not struck

    mutable app::InstrumentVisual visual_; // the main screen's pictures; they keep their animation between frames
    mutable app::RoomVisual room_;
};

} // namespace totem::testapp
