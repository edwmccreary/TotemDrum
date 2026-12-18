#include "HardwarePanel.h"

#include "totem/app/ControlIds.h"
#include "totem/hal/PanelLayout.h"

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace totem::testapp {

namespace {

struct Rect {
    float x, y, w, h; // millimetres, from the panel's top left corner
    bool contains(ImVec2 p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
};

// --- Layout: edit these to move things around ---------------------------------------------------
constexpr float kCentreX = HardwarePanel::kWidth / 2.0f;

constexpr Rect kDisplay{kCentreX - 154.0f / 2.0f, 10.0f, 154.0f, 86.0f}; // 7" diagonal, 800x480

constexpr float kPadPitch = 30.0f; // centre to centre
constexpr float kPadTop = 110.0f;
constexpr float kPadW = 26.0f;
constexpr float kPadH = 105.0f;
constexpr float kStripW = 22.0f; // Trill Bar: 22 x 101 mm
constexpr float kStripH = 101.0f;
constexpr float kPadButtonTop = 221.0f;
constexpr float kFunctionTop = 244.0f;
constexpr float kFunctionPitch = 24.0f;
constexpr float kButtonW = 16.0f;
constexpr float kButtonH = 9.0f;

constexpr float rowX(int index, int count, float pitch) {
    return kCentreX + (static_cast<float>(index) - static_cast<float>(count - 1) / 2.0f) * pitch;
}
constexpr Rect padRect(int i) { return {rowX(i, hal::kNumTouchPads, kPadPitch) - kPadW / 2.0f, kPadTop, kPadW, kPadH}; }
constexpr Rect stripRect(int i) {
    return {rowX(i, hal::kNumTouchPads, kPadPitch) - kStripW / 2.0f, kPadTop + (kPadH - kStripH) / 2.0f, kStripW, kStripH};
}
constexpr Rect padButtonRect(int i) {
    return {rowX(i, hal::kNumPadButtons, kPadPitch) - kButtonW / 2.0f, kPadButtonTop, kButtonW, kButtonH};
}
constexpr Rect functionButtonRect(int i) {
    return {rowX(i, hal::kNumFunctionButtons, kFunctionPitch) - kButtonW / 2.0f, kFunctionTop, kButtonW, kButtonH};
}

// --- How the mouse stands in for a hand ---------------------------------------------------------
constexpr float kFingerSize = 0.3f;        // a mouse has no contact size
constexpr double kPressureDelay = 0.15;    // seconds, so a quick click is a plain strike
constexpr double kPressureRise = 1.0;      // seconds from no pressure to full
constexpr float kPressureStep = 0.01f;
constexpr float kSideDeadZone = 2.0f;      // mm, so sliding up and down doesn't wiggle the pad
constexpr float kSideFullDrag = 20.0f;     // mm of dragging past the dead zone for a full tilt
constexpr float kSideTravel = 3.0f;        // mm the pad visibly moves

constexpr ImU32 kPanelColour = IM_COL32(38, 39, 43, 255);
constexpr ImU32 kPadColour = IM_COL32(62, 64, 70, 255);
constexpr ImU32 kPadPressedColour = IM_COL32(255, 120, 40, 255);
constexpr ImU32 kStripColour = IM_COL32(18, 18, 20, 255);
constexpr ImU32 kButtonColour = IM_COL32(88, 90, 98, 255);
constexpr ImU32 kButtonPressedColour = IM_COL32(225, 225, 230, 255);
constexpr ImU32 kOutlineColour = IM_COL32(110, 112, 120, 255);
constexpr ImU32 kTextColour = IM_COL32(205, 205, 210, 255);
constexpr ImU32 kFingerColour = IM_COL32(90, 200, 255, 255);
constexpr ImU32 kRestingColour = IM_COL32(150, 130, 220, 255);
constexpr ImU32 kOnColour = IM_COL32(80, 220, 120, 255);

// Where a height on the panel is on a strip: 0 = bottom, 1 = top.
float stripPosition(int pad, float yMm) {
    const Rect strip = stripRect(pad);
    return std::clamp(1.0f - (yMm - strip.y) / strip.h, 0.0f, 1.0f);
}

ImU32 mix(ImU32 a, ImU32 b, float amount) {
    const ImVec4 x = ImGui::ColorConvertU32ToFloat4(a);
    const ImVec4 y = ImGui::ColorConvertU32ToFloat4(b);
    auto lerp = [amount](float p, float q) { return p + (q - p) * amount; };
    return ImGui::ColorConvertFloat4ToU32({lerp(x.x, y.x), lerp(x.y, y.y), lerp(x.z, y.z), 1.0f});
}

} // namespace

void HardwarePanel::setWindowSize(float width, float height) {
    scale_ = std::max(0.1f, std::min(width / kWidth, height / kHeight));
    originX_ = (width - kWidth * scale_) / 2.0f;
    originY_ = (height - kHeight * scale_) / 2.0f;
}

void HardwarePanel::handle(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.button == SDL_BUTTON_LEFT)
            press(toMm(event.button.x, event.button.y));
        else if (event.button.button == SDL_BUTTON_RIGHT)
            toggleRest(toMm(event.button.x, event.button.y));
        break;
    case SDL_EVENT_MOUSE_MOTION: drag(toMm(event.motion.x, event.motion.y)); break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT)
            release();
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: release(); break; // the button-up may never reach us
    default: break;
    }
}

void HardwarePanel::press(ImVec2 mm) {
    release();
    for (int i = 0; i < hal::kNumTouchPads; ++i) {
        if (!padRect(i).contains(mm))
            continue;
        grab_ = Grab::Pad;
        pad_ = i;
        pressX_ = mm.x;
        pressTime_ = SDL_GetTicksNS();
        pressure_ = 0.0f;
        side_ = 0.0f;
        setFinger(mm.y);
        surface_.inject({hal::ControlType::PadStrike, static_cast<std::uint16_t>(i), velocity_});
        return;
    }
    if (const int id = buttonAt(mm); id >= 0 && id != latchedButton_) {
        grab_ = Grab::Button;
        button_ = static_cast<std::uint16_t>(id);
        surface_.inject({hal::ControlType::Button, button_, 1.0f});
    }
}

int HardwarePanel::buttonAt(ImVec2 mm) const {
    for (int i = 0; i < hal::kNumPadButtons; ++i)
        if (padButtonRect(i).contains(mm))
            return app::ids::kButtonPadBase + i;
    for (int i = 0; i < hal::kNumFunctionButtons; ++i)
        if (functionButtonRect(i).contains(mm))
            return app::ids::kButtonFunctionBase + i;
    return -1;
}

// A mouse is only one finger: the right button leaves things behind.
void HardwarePanel::toggleRest(ImVec2 mm) {
    for (int i = 0; i < hal::kNumTouchPads; ++i) {
        if (!padRect(i).contains(mm))
            continue;
        float& resting = fingers_[static_cast<std::size_t>(i)].resting;
        resting = resting >= 0.0f ? -1.0f : stripPosition(i, mm.y);
        sendStrip(i);
        return;
    }
    const int id = buttonAt(mm);
    if (id < 0 || (grab_ == Grab::Button && button_ == id))
        return;
    auto send = [this](int button, float value) {
        surface_.inject({hal::ControlType::Button, static_cast<std::uint16_t>(button), value});
    };
    const int before = latchedButton_;
    latchedButton_ = -1;
    if (before >= 0)
        send(before, 0.0f);
    if (before != id) {
        latchedButton_ = id;
        send(id, 1.0f);
    }
}

void HardwarePanel::drag(ImVec2 mm) {
    if (grab_ != Grab::Pad)
        return;
    setFinger(mm.y);
    const float dx = mm.x - pressX_;
    const float beyond = std::max(0.0f, std::abs(dx) - kSideDeadZone);
    const float side = std::copysign(std::min(1.0f, beyond / kSideFullDrag), dx);
    if (side != side_) {
        side_ = side;
        surface_.inject({hal::ControlType::PadSide, static_cast<std::uint16_t>(pad_), side});
    }
}

void HardwarePanel::release() {
    if (grab_ == Grab::Pad) {
        const auto id = static_cast<std::uint16_t>(pad_);
        surface_.inject({hal::ControlType::PadRelease, id, 0.0f});
        clearFinger();
        if (side_ != 0.0f)
            surface_.inject({hal::ControlType::PadSide, id, 0.0f}); // the spring
        side_ = 0.0f;
    } else if (grab_ == Grab::Button) {
        surface_.inject({hal::ControlType::Button, button_, 0.0f});
    }
    grab_ = Grab::None;
}

void HardwarePanel::setFinger(float yMm) {
    fingers_[static_cast<std::size_t>(pad_)].mouse = stripPosition(pad_, yMm);
    sendStrip(pad_);
}

void HardwarePanel::clearFinger() {
    fingers_[static_cast<std::size_t>(pad_)].mouse = -1.0f;
    sendStrip(pad_);
}

void HardwarePanel::sendStrip(int pad) {
    const Fingers& f = fingers_[static_cast<std::size_t>(pad)];
    hal::StripFrame frame;
    for (const float position : {f.resting, f.mouse})
        if (position >= 0.0f)
            frame.touches[frame.count++] = {position, kFingerSize};
    surface_.setStrip(pad, frame);
}

void HardwarePanel::update(Uint64 nowNs) {
    if (grab_ != Grab::Pad || nowNs < pressTime_)
        return;
    const double held = static_cast<double>(nowNs - pressTime_) * 1e-9;
    const auto pressure = static_cast<float>(std::clamp((held - kPressureDelay) / kPressureRise, 0.0, 1.0));
    if (pressure - pressure_ >= kPressureStep || (pressure >= 1.0f && pressure_ < 1.0f)) {
        pressure_ = pressure;
        surface_.inject({hal::ControlType::PadPressure, static_cast<std::uint16_t>(pad_), pressure});
    }
}

void HardwarePanel::draw(ImDrawList& out, const app::DrumMachine& machine) const {
    const float rounding = 2.0f * scale_;
    auto fill = [&](const Rect& r, ImU32 colour, float shiftX = 0.0f) {
        out.AddRectFilled(toPixels(r.x + shiftX, r.y), toPixels(r.x + shiftX + r.w, r.y + r.h), colour, rounding);
    };
    auto text = [&](float xMm, float yMm, float heightMm, ImU32 colour, const char* s) { // centred
        const float size = heightMm * scale_;
        const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, s);
        const ImVec2 p = toPixels(xMm, yMm);
        out.AddText(ImGui::GetFont(), size, {p.x - extent.x / 2.0f, p.y - extent.y / 2.0f}, colour, s);
    };
    auto button = [&](const Rect& r, int id, const char* label) {
        const bool down = (grab_ == Grab::Button && button_ == id) || latchedButton_ == id;
        fill(r, down ? kButtonPressedColour : kButtonColour);
        text(r.x + r.w / 2.0f, r.y + r.h / 2.0f, 5.0f, down ? kStripColour : kTextColour, label);
    };

    fill({0.0f, 0.0f, kWidth, kHeight}, kPanelColour);

    // Display: placeholder until the screen layout is designed.
    fill(kDisplay, IM_COL32(0, 0, 0, 255));
    out.AddRect(toPixels(kDisplay.x, kDisplay.y), toPixels(kDisplay.x + kDisplay.w, kDisplay.y + kDisplay.h),
                kOutlineColour, rounding);
    text(kCentreX, kDisplay.y + kDisplay.h / 2.0f, 6.0f, IM_COL32(120, 120, 125, 255), "7\" touch display  800 x 480");

    char label[8];
    for (int i = 0; i < hal::kNumTouchPads; ++i) {
        // Drawn from what the drum machine received, not from the mouse.
        const app::TouchPadState& state = machine.touchPad(i);
        const float shift = state.side * kSideTravel;
        const float glow = state.held ? 0.35f + 0.65f * state.pressure : 0.0f;
        fill(padRect(i), mix(kPadColour, kPadPressedColour, glow), shift);
        const Rect strip = stripRect(i);
        fill(strip, kStripColour, shift);
        for (int line = 1; line <= 2 && machine.noteRepeat(); ++line) { // the 3 repeat speed regions
            const float y = strip.y + strip.h * static_cast<float>(line) / 3.0f;
            out.AddLine(toPixels(strip.x + shift, y), toPixels(strip.x + strip.w + shift, y), kPadColour, 1.0f);
        }
        std::snprintf(label, sizeof(label), "%d", i + 1);
        text(strip.x + strip.w / 2.0f, kPadTop - 4.0f, 5.0f, kTextColour, label);
        for (const auto& touch : state.touches) {
            if (!touch.down)
                continue;
            const ImVec2 p = toPixels(strip.x + strip.w / 2.0f + shift, strip.y + (1.0f - touch.position) * strip.h);
            out.AddCircleFilled(p, (3.0f + 8.0f * touch.size) * scale_,
                                touch.resting ? kRestingColour : kFingerColour);
        }

        button(padButtonRect(i), app::ids::kButtonPadBase + i, label);
    }
    for (int i = 0; i < hal::kNumFunctionButtons; ++i) {
        std::snprintf(label, sizeof(label), "F%d", i + 1);
        const Rect r = functionButtonRect(i);
        button(r, app::ids::kButtonFunctionBase + i, label);
        const int id = app::ids::kButtonFunctionBase + i;
        if ((id == app::ids::kButtonRepeat && machine.noteRepeat()) || (id == app::ids::kButtonPitch && machine.settingPitch()))
            out.AddRect(toPixels(r.x, r.y), toPixels(r.x + r.w, r.y + r.h), kOnColour, rounding, 0, 1.0f * scale_);
    }
}

} // namespace totem::testapp
