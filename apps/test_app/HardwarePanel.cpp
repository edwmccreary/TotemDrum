#include "HardwarePanel.h"

#include "ImGuiCanvas.h"

#include "totem/app/ControlIds.h"
#include "totem/hal/PanelLayout.h"

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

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

// Keys for the top, middle and bottom of each touch strip.
constexpr SDL_Scancode kPadKeys[hal::kNumTouchPads][3] = {
    {SDL_SCANCODE_Q, SDL_SCANCODE_A, SDL_SCANCODE_Z}, {SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_X},
    {SDL_SCANCODE_E, SDL_SCANCODE_D, SDL_SCANCODE_C}, {SDL_SCANCODE_R, SDL_SCANCODE_F, SDL_SCANCODE_V},
    {SDL_SCANCODE_T, SDL_SCANCODE_G, SDL_SCANCODE_B}, {SDL_SCANCODE_Y, SDL_SCANCODE_H, SDL_SCANCODE_N},
    {SDL_SCANCODE_U, SDL_SCANCODE_J, SDL_SCANCODE_M}, {SDL_SCANCODE_I, SDL_SCANCODE_K, SDL_SCANCODE_COMMA},
};
constexpr float kKeyPositions[3] = {5.0f / 6.0f, 0.5f, 1.0f / 6.0f}; // the middle of each third of the strip

constexpr ImU32 kKeyLabelColour = IM_COL32(85, 87, 95, 255);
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
constexpr ImU32 kPedalZoneColour = IM_COL32(40, 34, 60, 255);
constexpr ImU32 kOnColour = IM_COL32(80, 220, 120, 255);
constexpr ImU32 kLitButtonColour = IM_COL32(60, 165, 95, 255);
constexpr ImU32 kScreenTextColour = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kScreenHintColour = IM_COL32(140, 140, 145, 255);
constexpr ImU32 kScreenBarColour = IM_COL32(110, 0, 0, 255);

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

ImVec4 HardwarePanel::displayRect() const {
    const ImVec2 origin = toPixels(kDisplay.x, kDisplay.y);
    return {origin.x, origin.y, kDisplay.w * scale_, kDisplay.h * scale_};
}

void HardwarePanel::press(ImVec2 mm) {
    release();
    if (!screenInOwnWindow_ && kDisplay.contains(mm))
        screenTouch_ = ImVec2{(mm.x - kDisplay.x) / kDisplay.w * static_cast<float>(app::kScreenWidth),
                              (mm.y - kDisplay.y) / kDisplay.h * static_cast<float>(app::kScreenHeight)};
    for (int i = 0; i < hal::kNumTouchPads; ++i) {
        if (!padRect(i).contains(mm))
            continue;
        grab_ = Grab::Pad;
        pad_ = i;
        pressX_ = mm.x;
        side_ = 0.0f;
        shaking_ = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0; // a hand on the pad, to shake a tambourine
        if (shaking_)
            return;
        setFinger(mm.y);
        fingerDown(i);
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
    if (!shaking_)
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
        if (!shaking_) {
            clearFinger();
            fingerUp(pad_);
        }
        shaking_ = false;
        if (side_ != 0.0f)
            surface_.inject({hal::ControlType::PadSide, id, 0.0f}); // the spring
        side_ = 0.0f;
    } else if (grab_ == Grab::Button) {
        surface_.inject({hal::ControlType::Button, button_, 0.0f});
    }
    grab_ = Grab::None;
}

void HardwarePanel::fingerDown(int pad) {
    Fingers& f = fingers_[static_cast<std::size_t>(pad)];
    if (f.pressing++ == 0) {
        f.pressTime = SDL_GetTicksNS();
        f.pressure = 0.0f;
    }
    surface_.inject({hal::ControlType::PadStrike, static_cast<std::uint16_t>(pad), velocity_[static_cast<std::size_t>(pad)]});
}

void HardwarePanel::fingerUp(int pad) {
    Fingers& f = fingers_[static_cast<std::size_t>(pad)];
    if (f.pressing > 0 && --f.pressing == 0)
        surface_.inject({hal::ControlType::PadRelease, static_cast<std::uint16_t>(pad), 0.0f});
}

bool HardwarePanel::handleKey(const SDL_Event& event) {
    if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP)
        return false;
    for (int pad = 0; pad < hal::kNumTouchPads; ++pad)
        for (std::size_t region = 0; region < 3; ++region) {
            if (event.key.scancode != kPadKeys[pad][region])
                continue;
            float& finger = fingers_[static_cast<std::size_t>(pad)].keys[region];
            const bool down = event.type == SDL_EVENT_KEY_DOWN;
            if (down == (finger >= 0.0f)) // auto-repeat, or a key-up we already handled
                return true;
            finger = down ? kKeyPositions[region] : -1.0f;
            sendStrip(pad); // the finger lands, then the strike: as the hardware reports them
            if (down)
                fingerDown(pad);
            else
                fingerUp(pad);
            return true;
        }
    return false;
}

// The key-up of a key never arrives when another program takes the keyboard.
void HardwarePanel::releaseKeys() {
    for (int pad = 0; pad < hal::kNumTouchPads; ++pad)
        for (std::size_t region = 0; region < 3; ++region) {
            float& finger = fingers_[static_cast<std::size_t>(pad)].keys[region];
            if (finger < 0.0f)
                continue;
            finger = -1.0f;
            sendStrip(pad);
            fingerUp(pad);
        }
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
    for (const float position : {f.resting, f.mouse, f.keys[0], f.keys[1], f.keys[2]})
        if (position >= 0.0f && frame.count < hal::kMaxTouchesPerPad)
            frame.touches[frame.count++] = {position, kFingerSize};
    surface_.setStrip(pad, frame);
}

void HardwarePanel::update(Uint64 nowNs) {
    if (SDL_GetKeyboardFocus() == nullptr) // neither of our windows has the keyboard
        releaseKeys();
    for (int pad = 0; pad < hal::kNumTouchPads; ++pad) {
        Fingers& f = fingers_[static_cast<std::size_t>(pad)];
        if (f.pressing == 0 || nowNs < f.pressTime)
            continue;
        const double held = static_cast<double>(nowNs - f.pressTime) * 1e-9;
        const auto pressure = static_cast<float>(std::clamp((held - kPressureDelay) / kPressureRise, 0.0, 1.0));
        if (pressure - f.pressure >= kPressureStep || (pressure >= 1.0f && f.pressure < 1.0f)) {
            f.pressure = pressure;
            surface_.inject({hal::ControlType::PadPressure, static_cast<std::uint16_t>(pad), pressure});
        }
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
    auto button = [&](const Rect& r, int id, const char* label, bool lit = false) {
        const bool down = (grab_ == Grab::Button && button_ == id) || latchedButton_ == id;
        fill(r, down ? kButtonPressedColour : lit ? kLitButtonColour : kButtonColour);
        text(r.x + r.w / 2.0f, r.y + r.h / 2.0f, 5.0f, down || lit ? kStripColour : kTextColour, label);
    };

    fill({0.0f, 0.0f, kWidth, kHeight}, kPanelColour);
    if (screenInOwnWindow_) {
        out.AddRectFilled(toPixels(kDisplay.x, kDisplay.y), toPixels(kDisplay.x + kDisplay.w, kDisplay.y + kDisplay.h),
                          IM_COL32(12, 12, 14, 255));
        text(kDisplay.x + kDisplay.w / 2.0f, kDisplay.y + kDisplay.h / 2.0f, 4.0f, kKeyLabelColour,
             "The screen is in its own window");
        out.AddRect(toPixels(kDisplay.x, kDisplay.y), toPixels(kDisplay.x + kDisplay.w, kDisplay.y + kDisplay.h),
                    kOutlineColour, 0.0f, 0, 1.0f);
    } else {
        drawScreen(out, machine, toPixels(kDisplay.x, kDisplay.y), toPixels(kDisplay.x + kDisplay.w, kDisplay.y + kDisplay.h));
    }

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
        if (const float zone = machine.pedalZone(i); zone > 0.0f) { // a hi-hat: the pedal below the line
            const float y = strip.y + strip.h * (1.0f - zone);
            out.AddRectFilled(toPixels(strip.x + shift, y), toPixels(strip.x + strip.w + shift, strip.y + strip.h),
                              kPedalZoneColour);
            out.AddLine(toPixels(strip.x + shift, y), toPixels(strip.x + strip.w + shift, y), kRestingColour, 1.5f);
        }
        std::snprintf(label, sizeof(label), "%d", i + 1);
        text(strip.x + strip.w / 2.0f, kPadTop - 4.0f, 5.0f, kTextColour, label);
        for (std::size_t region = 0; region < 3; ++region) { // the keys that play it
            const char* key = SDL_GetKeyName(SDL_GetKeyFromScancode(kPadKeys[i][region], SDL_KMOD_NONE, false));
            text(strip.x + strip.w - 3.5f + shift, strip.y + (1.0f - kKeyPositions[region]) * strip.h, 4.0f,
                 kKeyLabelColour, key);
        }
        for (const auto& touch : state.touches) {
            if (!touch.down)
                continue;
            const ImVec2 p = toPixels(strip.x + strip.w / 2.0f + shift, strip.y + (1.0f - touch.position) * strip.h);
            out.AddCircleFilled(p, (3.0f + 8.0f * touch.size) * scale_,
                                touch.resting ? kRestingColour : kFingerColour);
        }

        button(padButtonRect(i), app::ids::kButtonPadBase + i, label, machine.padButtonLit(i));
    }
    for (int i = 0; i < hal::kNumFunctionButtons; ++i) {
        const Rect r = functionButtonRect(i);
        std::snprintf(label, sizeof(label), "Num %d", i + 1); // its key
        text(r.x + r.w / 2.0f, r.y + r.h + 3.5f, 3.5f, kKeyLabelColour, label);
        std::snprintf(label, sizeof(label), "F%d", i + 1);
        button(r, app::ids::kButtonFunctionBase + i, label);
        const int id = app::ids::kButtonFunctionBase + i;
        const app::FunctionMode mode = machine.toggledMode();
        const bool on = (id == app::ids::kButtonRepeat && machine.noteRepeat()) ||
                        (id == app::ids::kButtonPitch && machine.settingPitch()) ||
                        (id == app::ids::kButtonPadControl && mode == app::FunctionMode::PadControl) ||
                        (id == app::ids::kButtonEdit && mode == app::FunctionMode::Edit) ||
                        (id == app::ids::kButtonSequence && mode == app::FunctionMode::Sequence);
        if (on)
            out.AddRect(toPixels(r.x, r.y), toPixels(r.x + r.w, r.y + r.h), kOnColour, rounding, 0, 1.0f * scale_);
    }
}

// The 800 x 480 touch display, drawn from what the drum machine says it shows.
void HardwarePanel::drawScreen(ImDrawList& out, const app::DrumMachine& machine, ImVec2 origin, ImVec2 end) const {
    const app::ScreenView view = machine.screen();
    const float sx = (end.x - origin.x) / static_cast<float>(app::kScreenWidth); // panel pixels per screen pixel
    const float sy = (end.y - origin.y) / static_cast<float>(app::kScreenHeight);
    auto at = [&](float x, float y) { return ImVec2{origin.x + x * sx, origin.y + y * sy}; };

    // Text as large as fits in w x h screen pixels (at most `largest` high), centred on (x, y).
    auto fitted = [&](float x, float y, float w, float h, float largest, ImU32 colour, const std::string& s) {
        ImFont* font = ImGui::GetFont();
        const ImVec2 unit = font->CalcTextSizeA(1.0f, FLT_MAX, 0.0f, s.c_str());
        if (unit.x <= 0.0f)
            return;
        const float size = std::min({w * sx / unit.x, h * sy / unit.y, largest * sy});
        const auto lines = static_cast<float>(std::count(s.begin(), s.end(), '\n') + 1);
        const float lineHeight = size * unit.y / lines;
        std::size_t start = 0;
        float top = origin.y + y * sy - unit.y * size / 2.0f;
        while (start <= s.size()) { // each line centred
            const std::size_t stop = std::min(s.find('\n', start), s.size());
            const std::string line = s.substr(start, stop - start);
            const float width = font->CalcTextSizeA(size, FLT_MAX, 0.0f, line.c_str()).x;
            out.AddText(font, size, {origin.x + x * sx - width / 2.0f, top}, colour, line.c_str());
            top += lineHeight;
            start = stop + 1;
        }
    };

    out.AddRectFilled(origin, end, IM_COL32(0, 0, 0, 255));
    constexpr auto kSplit = static_cast<float>(app::kSplitX);
    constexpr auto kH = static_cast<float>(app::kScreenHeight);
    const double seconds = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    // The right half when the left shows the instrument, else the whole screen.
    const float left = view.instrument ? kSplit : 0.0f;
    const float width = static_cast<float>(app::kScreenWidth) - left;
    if (view.instrument) {
        // Same scale both ways, so circles stay round; the panel's display isn't exactly 5:3.
        const float scale = std::min(sx, sy);
        const ImVec2 corner{origin.x + (end.x - origin.x - scale * static_cast<float>(app::kScreenWidth)) / 2.0f,
                            origin.y + (end.y - origin.y - scale * static_cast<float>(app::kScreenHeight)) / 2.0f};
        ImGuiCanvas canvas(out, corner, scale);
        const InstrumentView& instrument = machine.instrumentView();
        const app::TouchPadState* touch = instrument.pad >= 0 ? &machine.touchPad(instrument.pad) : nullptr;
        out.PushClipRect(origin, at(kSplit, kH), true);
        visual_.draw(canvas, instrument, touch, seconds, {0.0f, 0.0f, kSplit, kH});
        out.PopClipRect();
        if (view.room) {
            out.PushClipRect(at(kSplit, 0.0f), end, true);
            room_.draw(canvas, machine, seconds, {kSplit, 0.0f, width, kH});
            out.PopClipRect();
        }
        out.AddLine(at(kSplit, 0.0f), at(kSplit, kH), IM_COL32(70, 70, 75, 255), std::max(1.0f, sx));
    }
    const float line = std::max(1.0f, 2.0f * sx);
    for (const app::ScreenView::Tab& tab : view.tabs) { // the page tabs, along the top
        const ImVec2 a = at(tab.x, tab.y), b = at(tab.x + tab.w, tab.y + tab.h);
        if (tab.open)
            out.AddRectFilled(a, b, kScreenTextColour);
        const ImU32 colour = tab.open ? IM_COL32(0, 0, 0, 255) : tab.enabled ? kScreenTextColour : kScreenHintColour;
        fitted(tab.x + tab.w / 2.0f, tab.y + tab.h / 2.0f, tab.w * 0.86f, tab.h * 0.8f, tab.h * 0.4f, colour, tab.name);
        out.AddRect(a, b, kScreenTextColour, 0.0f, 0, line);
    }
    if (view.grid) {
        constexpr int kColumns = 4;
        const float top = view.tabs.empty() ? 0.0f : static_cast<float>(app::kTabBarHeight);
        const float cellW = width / kColumns;
        const float cellH = (kH - top) / 2.0f;
        for (std::size_t i = 0; i < view.cells.size(); ++i) {
            const auto& cell = view.cells[i];
            const float x = left + cellW * static_cast<float>(i % kColumns);
            const float y = top + cellH * static_cast<float>(i / kColumns);
            if (cell.used) {
                out.AddRectFilled(at(x, y), at(x + cellW * std::clamp(cell.value, 0.0f, 1.0f), y + cellH),
                                  kScreenBarColour);
                fitted(x + cellW / 2.0f, y + cellH / 2.0f, cellW * 0.88f, cellH * 0.8f, cellH * 0.36f,
                       kScreenTextColour, cell.name);
            }
            out.AddRect(at(x, y), at(x + cellW, y + cellH), kScreenTextColour, 0.0f, 0, line);
        }
    } else if (!view.room) {
        const float w = width, cx = left + width / 2.0f;
        constexpr auto h = static_cast<float>(app::kScreenHeight);
        fitted(cx, h / 2.0f, w * 0.8f, h * 0.2f, h * 0.2f, kScreenTextColour, view.text);
        if (!view.hint.empty())
            fitted(cx, h * 0.68f, w * 0.8f, h * 0.06f, h * 0.06f, kScreenHintColour, view.hint);
    }
    out.AddRect(origin, end, kOutlineColour, 0.0f, 0, 1.0f);
}

} // namespace totem::testapp
