#pragma once

#include <algorithm>
#include <cstdint>

namespace totem {

enum class PlayMode : std::uint8_t {
    OneShot, // plays to the end of the sample regardless of note-off
    Gate,    // note-off starts the release, whose length the player controls (see Sampler)
};

enum class PadParam : std::uint8_t {
    Gain,                // linear, >= 0
    Pan,                 // -1 (left) .. +1 (right)
    Tune,                // semitones, -48 .. +48
    Attack,              // milliseconds
    Release,             // milliseconds
    VelocitySensitivity, // 0 (always full level) .. 1 (fully velocity scaled)
    PressureToGain,      // 0 .. 1: how strongly continuous pad pressure scales the level
    ChokeGroup,          // 0 = none, 1..15
    PlayMode,            // 0 = one-shot, 1 = gate
};

struct PadSettings {
    float gain = 1.0f;
    float pan = 0.0f;
    float tuneSemitones = 0.0f;
    float attackMs = 0.0f;
    float releaseMs = 600.0f;
    float velocitySensitivity = 1.0f;
    float pressureToGain = 0.0f;
    int chokeGroup = 0;
    PlayMode playMode = PlayMode::Gate;
};

inline void applyPadParam(PadSettings& s, PadParam param, float v) noexcept {
    switch (param) {
    case PadParam::Gain: s.gain = std::max(0.0f, v); break;
    case PadParam::Pan: s.pan = std::clamp(v, -1.0f, 1.0f); break;
    case PadParam::Tune: s.tuneSemitones = std::clamp(v, -48.0f, 48.0f); break;
    case PadParam::Attack: s.attackMs = std::clamp(v, 0.0f, 10000.0f); break;
    case PadParam::Release: s.releaseMs = std::clamp(v, 0.0f, 20000.0f); break;
    case PadParam::VelocitySensitivity: s.velocitySensitivity = std::clamp(v, 0.0f, 1.0f); break;
    case PadParam::PressureToGain: s.pressureToGain = std::clamp(v, 0.0f, 1.0f); break;
    case PadParam::ChokeGroup: s.chokeGroup = std::clamp(static_cast<int>(v), 0, 15); break;
    case PadParam::PlayMode: s.playMode = v >= 0.5f ? PlayMode::Gate : PlayMode::OneShot; break;
    }
}

} // namespace totem
