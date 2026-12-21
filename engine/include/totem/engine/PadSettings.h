#pragma once

#include <algorithm>
#include <cmath>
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
    InRoom,              // 0 = dry (straight to the mix, panned), 1 = heard in the room (see Room.h)
    RoomX,               // metres from the origin: + right (as the room is drawn)
    RoomY,               // metres from the origin: + towards the front wall
    RoomZ,               // metres from the origin: + up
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
    bool inRoom = false; // where the pad stands in the room: relative to the room's origin, in metres
    float roomX = 0.0f;
    float roomY = 1.0f;
    float roomZ = 1.0f;
};

// The range a pad setting is edited in, e.g. on the touch display. Tune is in whole semitones.
struct PadParamRange {
    float min = 0.0f;
    float max = 1.0f;
    bool logarithmic = false;

    float toValue(float normalised) const noexcept {
        normalised = std::clamp(normalised, 0.0f, 1.0f);
        if (logarithmic)
            return min * std::pow(max / min, normalised);
        return min + (max - min) * normalised;
    }
    float toNormalised(float value) const noexcept {
        if (logarithmic)
            return std::clamp(std::log(std::max(value, min) / min) / std::log(max / min), 0.0f, 1.0f);
        return std::clamp((value - min) / (max - min), 0.0f, 1.0f);
    }
};

constexpr PadParamRange padParamRange(PadParam param) noexcept {
    switch (param) {
    case PadParam::Gain: return {0.0f, 2.0f};
    case PadParam::Pan: return {-1.0f, 1.0f};
    case PadParam::Tune: return {-24.0f, 24.0f};
    case PadParam::Attack: return {1.0f, 2000.0f, true};
    case PadParam::Release: return {10.0f, 5000.0f, true};
    case PadParam::VelocitySensitivity: return {0.0f, 1.0f};
    case PadParam::PressureToGain: return {0.0f, 1.0f};
    case PadParam::ChokeGroup: return {0.0f, 15.0f};
    case PadParam::PlayMode: return {0.0f, 1.0f};
    case PadParam::InRoom: return {0.0f, 1.0f};
    case PadParam::RoomX:
    case PadParam::RoomY: return {-20.0f, 20.0f};
    case PadParam::RoomZ: return {-5.0f, 10.0f};
    }
    return {};
}

// The setting that pad control mode (F2) plays with when it isn't the pitch: a pad setting, or
// a setting of a node of the pad's calculated instrument. Each note carries its own value of it
// in kLevelControl.
struct LevelTarget {
    enum class Kind : std::uint8_t { None, Pad, Node };
    Kind kind = Kind::None;
    PadParam padParam = PadParam::Gain; // Kind::Pad
    std::uint16_t node = 0;             // Kind::Node: node id
    std::uint8_t param = 0;             //            and its setting

    bool operator==(const LevelTarget&) const = default;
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
    case PadParam::InRoom: s.inRoom = v >= 0.5f; break;
    case PadParam::RoomX: s.roomX = std::clamp(v, -20.0f, 20.0f); break;
    case PadParam::RoomY: s.roomY = std::clamp(v, -20.0f, 20.0f); break;
    case PadParam::RoomZ: s.roomZ = std::clamp(v, -5.0f, 10.0f); break;
    }
}

} // namespace totem
