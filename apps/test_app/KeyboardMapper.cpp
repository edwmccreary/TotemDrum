#include "KeyboardMapper.h"

#include "totem/app/ControlIds.h"

#include <SDL3/SDL_keyboard.h>

namespace totem::testapp {

namespace {

struct KeyBinding {
    SDL_Scancode key;
    std::uint16_t button;
};

// Edit this table to remap keys.
constexpr KeyBinding kKeyBindings[] = {
    {SDL_SCANCODE_SPACE, app::ids::kButtonPlay},
    {SDL_SCANCODE_LALT, app::ids::kButtonPause},
    {SDL_SCANCODE_RCTRL, app::ids::kButtonRecord},
    {SDL_SCANCODE_RALT, app::ids::kButtonUndo},
    {SDL_SCANCODE_F1, app::ids::kButtonFunctionBase + 0},
    {SDL_SCANCODE_F2, app::ids::kButtonFunctionBase + 1},
    {SDL_SCANCODE_F3, app::ids::kButtonFunctionBase + 2},
    {SDL_SCANCODE_F4, app::ids::kButtonFunctionBase + 3},
    {SDL_SCANCODE_F5, app::ids::kButtonFunctionBase + 4},
};

constexpr int kJogShiftMultiplier = 10;

} // namespace

bool KeyboardMapper::handle(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        for (const auto& binding : kKeyBindings) {
            if (event.key.scancode != binding.key)
                continue;
            if (event.key.repeat) // auto-repeat is not a new press
                return true;
            const float value = event.type == SDL_EVENT_KEY_DOWN ? 1.0f : 0.0f;
            surface_.inject({hal::ControlType::Button, binding.button, value});
            return true;
        }
        return false;
    }

    case SDL_EVENT_MOUSE_WHEEL: {
        const bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        int notches = event.wheel.integer_y; // whole notches; SDL accumulates fractional scrolling
        if (notches == 0 && shift)
            notches = -event.wheel.integer_x; // some systems turn Shift+wheel into horizontal scroll
        if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED)
            notches = -notches;
        if (notches == 0)
            return true;
        if (shift)
            notches *= kJogShiftMultiplier;
        surface_.inject({hal::ControlType::Encoder, app::ids::kEncoderJog, static_cast<float>(notches)});
        return true;
    }

    default: return false;
    }
}

} // namespace totem::testapp
