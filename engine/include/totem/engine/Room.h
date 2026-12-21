#pragma once

#include "totem/engine/Config.h"
#include "totem/engine/PadSettings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace totem {

// The room the pads are heard in: a box, its walls, and where the listener and the origin are.
//
// Room coordinates, in metres: x to the right, y towards the front wall, z up. The origin of these
// is the middle of the floor, so the room spans x -width/2..width/2, y -depth/2..depth/2 and
// z 0..height. The *origin point* is an offset from there; the listener and every pad stand
// relative to the origin point, so moving it moves them all, and resizing the room keeps it the
// same distance from the middle of the floor.
enum class RoomParam : std::uint8_t {
    Width,  // metres, x
    Depth,  // metres, y
    Height, // metres, z
    Bounce, // 0 = dead walls (no echoes) .. 1 = very live (hard, bare walls)
    Tone,   // 0 = soft walls that soak up the highs (dark) .. 1 = hard walls that keep them (bright)
    OriginX, OriginY, OriginZ,       // metres from the middle of the floor
    ListenerX, ListenerY, ListenerZ, // metres from the origin point (z = ear height above it)
    Facing,       // degrees: 0 = facing the front wall, + = turned to the right
    AllowOutside, // 0 = points outside the walls are heard (and drawn) just inside them, 1 = outside
    Headphones,   // 1 = binaural (a modelled head, for headphones), 0 = speaker stereo
};
inline constexpr int kNumRoomParams = static_cast<int>(RoomParam::Headphones) + 1;

struct RoomVec {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline RoomVec operator+(RoomVec a, RoomVec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline RoomVec operator-(RoomVec a, RoomVec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline RoomVec operator*(RoomVec a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float length(RoomVec a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

struct RoomSettings {
    float width = 6.0f, depth = 5.0f, height = 3.0f;
    float bounce = 0.5f;
    float tone = 0.5f;
    RoomVec origin{};                    // from the middle of the floor
    RoomVec listener{0.0f, -1.0f, 1.2f}; // from the origin point
    float facing = 0.0f;                 // degrees
    bool allowOutside = false;
    bool headphones = false;
};

struct RoomParamRange {
    float min = 0.0f, max = 1.0f;
    float toValue(float normalised) const noexcept { return min + (max - min) * std::clamp(normalised, 0.0f, 1.0f); }
    float toNormalised(float value) const noexcept { return std::clamp((value - min) / (max - min), 0.0f, 1.0f); }
};

constexpr RoomParamRange roomParamRange(RoomParam param) noexcept {
    switch (param) {
    case RoomParam::Width:
    case RoomParam::Depth: return {2.0f, 30.0f};
    case RoomParam::Height: return {2.0f, 15.0f};
    case RoomParam::OriginX:
    case RoomParam::OriginY: return {-15.0f, 15.0f};
    case RoomParam::OriginZ: return {0.0f, 10.0f};
    case RoomParam::ListenerX:
    case RoomParam::ListenerY: return {-20.0f, 20.0f};
    case RoomParam::ListenerZ: return {-5.0f, 10.0f};
    case RoomParam::Facing: return {-180.0f, 180.0f};
    default: return {0.0f, 1.0f};
    }
}

constexpr const char* roomParamName(RoomParam param) noexcept {
    switch (param) {
    case RoomParam::Width: return "Width";
    case RoomParam::Depth: return "Depth";
    case RoomParam::Height: return "Height";
    case RoomParam::Bounce: return "Bounce";
    case RoomParam::Tone: return "Tone";
    case RoomParam::OriginX: return "Origin X";
    case RoomParam::OriginY: return "Origin Y";
    case RoomParam::OriginZ: return "Origin Z";
    case RoomParam::ListenerX: return "Listener X";
    case RoomParam::ListenerY: return "Listener Y";
    case RoomParam::ListenerZ: return "Listener Z";
    case RoomParam::Facing: return "Facing";
    case RoomParam::AllowOutside: return "Allow outside";
    case RoomParam::Headphones: return "Headphones";
    }
    return "";
}

inline float roomParamValue(const RoomSettings& s, RoomParam param) noexcept {
    switch (param) {
    case RoomParam::Width: return s.width;
    case RoomParam::Depth: return s.depth;
    case RoomParam::Height: return s.height;
    case RoomParam::Bounce: return s.bounce;
    case RoomParam::Tone: return s.tone;
    case RoomParam::OriginX: return s.origin.x;
    case RoomParam::OriginY: return s.origin.y;
    case RoomParam::OriginZ: return s.origin.z;
    case RoomParam::ListenerX: return s.listener.x;
    case RoomParam::ListenerY: return s.listener.y;
    case RoomParam::ListenerZ: return s.listener.z;
    case RoomParam::Facing: return s.facing;
    case RoomParam::AllowOutside: return s.allowOutside ? 1.0f : 0.0f;
    case RoomParam::Headphones: return s.headphones ? 1.0f : 0.0f;
    }
    return 0.0f;
}

inline void applyRoomParam(RoomSettings& s, RoomParam param, float v) noexcept {
    const RoomParamRange r = roomParamRange(param);
    v = std::clamp(v, r.min, r.max);
    switch (param) {
    case RoomParam::Width: s.width = v; break;
    case RoomParam::Depth: s.depth = v; break;
    case RoomParam::Height: s.height = v; break;
    case RoomParam::Bounce: s.bounce = v; break;
    case RoomParam::Tone: s.tone = v; break;
    case RoomParam::OriginX: s.origin.x = v; break;
    case RoomParam::OriginY: s.origin.y = v; break;
    case RoomParam::OriginZ: s.origin.z = v; break;
    case RoomParam::ListenerX: s.listener.x = v; break;
    case RoomParam::ListenerY: s.listener.y = v; break;
    case RoomParam::ListenerZ: s.listener.z = v; break;
    case RoomParam::Facing: s.facing = v; break;
    case RoomParam::AllowOutside: s.allowOutside = v >= 0.5f; break;
    case RoomParam::Headphones: s.headphones = v >= 0.5f; break;
    }
}

// --- Geometry, shared by the sound and the picture of it ---------------------------------------

namespace room {

inline constexpr float kSpeedOfSound = 343.0f; // m/s
inline constexpr float kInside = 0.1f;         // a point kept inside stays this far from the walls
inline constexpr float kNearest = 0.5f;        // nothing is heard as closer than this (m)

// How much of the sound's energy the walls soak up, from Bounce: 90 % (dead) down to 6 % (very live),
// evenly in ratio, so a room's echo grows steadily as Bounce goes up.
inline float absorption(const RoomSettings& s) { return 0.9f * std::pow(0.06f / 0.9f, std::clamp(s.bounce, 0.0f, 1.0f)); }

// How much of the sound a wall gives back (pressure).
inline float reflection(const RoomSettings& s) { return std::sqrt(1.0f - absorption(s)); }

// How much of the sound gets through a wall to the other side (pressure): less through hard walls.
inline float transmission(const RoomSettings& s) { return 0.3f * (1.0f - 0.8f * std::clamp(s.bounce, 0.0f, 1.0f)); }

// Seconds for the room's echo to die away by 60 dB (Eyring's formula).
inline float decaySeconds(const RoomSettings& s) {
    const float volume = s.width * s.depth * s.height;
    const float surface = 2.0f * (s.width * s.depth + s.width * s.height + s.depth * s.height);
    const float r = reflection(s);
    return 0.161f * volume / (surface * -std::log(r * r));
}

// The average distance sound goes between two walls.
inline float meanFreePath(const RoomSettings& s) {
    const float volume = s.width * s.depth * s.height;
    const float surface = 2.0f * (s.width * s.depth + s.width * s.height + s.depth * s.height);
    return 4.0f * volume / surface;
}

inline bool inside(const RoomSettings& s, RoomVec p) {
    return std::abs(p.x) <= s.width / 2.0f && std::abs(p.y) <= s.depth / 2.0f && p.z >= 0.0f && p.z <= s.height;
}

inline RoomVec keptInside(const RoomSettings& s, RoomVec p) {
    const float hx = std::max(0.0f, s.width / 2.0f - kInside), hy = std::max(0.0f, s.depth / 2.0f - kInside);
    return {std::clamp(p.x, -hx, hx), std::clamp(p.y, -hy, hy), std::clamp(p.z, std::min(kInside, s.height / 2.0f),
                                                                          std::max(s.height / 2.0f, s.height - kInside))};
}

// Where a point given relative to the origin point is in the room, as it is heard and drawn.
inline RoomVec place(const RoomSettings& s, RoomVec relative) {
    const RoomVec p = s.origin + relative;
    return s.allowOutside ? p : keptInside(s, p);
}
inline RoomVec listenerPlace(const RoomSettings& s) { return place(s, s.listener); }
inline RoomVec padPlace(const RoomSettings& s, const PadSettings& pad) { return place(s, {pad.roomX, pad.roomY, pad.roomZ}); }

// The six walls, in this order: left (-x), right (+x), back (-y), front (+y), floor, ceiling.
inline constexpr int kWalls = 6;

// The mirror image of a point in a wall: an echo off that wall seems to come from there.
inline RoomVec mirrored(const RoomSettings& s, RoomVec p, int wall) {
    switch (wall) {
    case 0: return {-s.width - p.x, p.y, p.z};
    case 1: return {s.width - p.x, p.y, p.z};
    case 2: return {p.x, -s.depth - p.y, p.z};
    case 3: return {p.x, s.depth - p.y, p.z};
    case 4: return {p.x, p.y, -p.z};
    default: return {p.x, p.y, 2.0f * s.height - p.z};
    }
}

// Where the echo from `source` off `wall` reaches it on its way to `listener`.
inline RoomVec bouncePoint(const RoomSettings& s, RoomVec source, RoomVec listener, int wall) {
    const RoomVec image = mirrored(s, source, wall);
    float t = 0.5f;
    switch (wall) {
    case 0: t = (-s.width / 2.0f - listener.x) / (image.x - listener.x); break;
    case 1: t = (s.width / 2.0f - listener.x) / (image.x - listener.x); break;
    case 2: t = (-s.depth / 2.0f - listener.y) / (image.y - listener.y); break;
    case 3: t = (s.depth / 2.0f - listener.y) / (image.y - listener.y); break;
    case 4: t = (0.0f - listener.z) / (image.z - listener.z); break;
    default: t = (s.height - listener.z) / (image.z - listener.z); break;
    }
    if (!std::isfinite(t))
        t = 0.5f;
    return listener + (image - listener) * std::clamp(t, 0.0f, 1.0f);
}

// A way the sound of a pad reaches the listener: straight, or off one wall.
struct Path {
    RoomVec from;       // where it seems to come from (the pad, or its mirror image)
    float distance = 0; // metres travelled
    float gain = 0;     // pressure, for a sound of 1 at 1 m
    bool echo = false;
    bool throughWall = false; // the pad and the listener are on different sides of the walls
};

// The paths from a pad at `source` to the listener: the direct one first, then one echo per wall
// (only when both are inside the room). Returns how many it filled in.
inline int paths(const RoomSettings& s, RoomVec source, RoomVec listener, std::array<Path, 1 + kWalls>& out) {
    const bool sourceIn = inside(s, source), listenerIn = inside(s, listener);
    Path& direct = out[0];
    direct.from = source;
    direct.distance = length(source - listener);
    direct.gain = 1.0f / std::max(direct.distance, kNearest);
    direct.echo = false;
    direct.throughWall = sourceIn != listenerIn;
    if (direct.throughWall)
        direct.gain *= transmission(s);
    if (!sourceIn || !listenerIn)
        return 1;
    const float r = reflection(s);
    for (int w = 0; w < kWalls; ++w) {
        Path& p = out[static_cast<std::size_t>(1 + w)];
        p.from = mirrored(s, source, w);
        p.distance = length(p.from - listener);
        p.gain = r / std::max(p.distance, kNearest);
        p.echo = true;
        p.throughWall = false;
    }
    return 1 + kWalls;
}

} // namespace room

// --- The sound -----------------------------------------------------------------------------------

// Renders the pads that stand in the room: each pad's dry sound (mono, before any panning) goes
// to the listener's ears straight and off each of the six walls, delayed by the distance it
// travels and quieter with it, the echoes darker the softer the walls are (Tone); the reverb of the
// whole room (a feedback delay network whose length and decay follow from the room's size and
// walls) follows. Heard with headphones, each path reaches the two ears through a modelled head:
// the far ear later (up to 0.65 ms) and in the head's shadow (fewer highs), and the outer ear's
// own echoes, which move with height and are darker from behind. On speakers, each path is panned
// by its direction, darker from behind. A pad on the other side of the walls from the listener is
// heard through them: quieter and muffled, without the room's echoes.
//
// Audio thread only (setters included), apart from prepare().
class Room {
public:
    static constexpr int kMaxBlock = 256; // frames per process() call

    void prepare(double sampleRate);
    void setParam(RoomParam param, float value) noexcept;
    void setPadParam(int pad, PadParam param, float value) noexcept; // InRoom, RoomX/Y/Z
    const RoomSettings& settings() const noexcept { return settings_; }
    bool inRoom(int pad) const noexcept { return pads_[static_cast<std::size_t>(pad)].settings.inRoom; }

    // The buffer each pad in the room adds its sound to (kMaxBlock frames), or nullptr for a dry
    // pad: left plus right of its sound panned to the centre, as it would go to the mix. clear() before rendering the pads, then process() adds the room to outL/outR.
    float* bus(int pad) noexcept;
    void clear(int numFrames) noexcept;
    // Adds what the listener hears to outL/outR. A pad given its own buffers in padL/padR (not
    // nullptr) is heard there instead (straight and off the walls; the reverb tail, shared by all
    // pads, still goes to outL/outR): to put it through effects after the room.
    void process(float* outL, float* outR, int numFrames, float* const* padL = nullptr,
                 float* const* padR = nullptr) noexcept;
    void silence() noexcept;

private:
    struct Filter { // one pole low-pass
        float a = 1.0f, z = 0.0f;
        float run(float x) noexcept { return z += a * (x - z); }
    };
    struct Shelf { // the head's shadow: a first-order shelf (Brown and Duda's spherical head)
        float b0 = 1.0f, b1 = 0.0f, a1 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        float run(float x) noexcept {
            const float y = b0 * x + b1 * x1 - a1 * y1;
            x1 = x;
            y1 = y;
            return y;
        }
    };
    // How one path reaches one ear.
    struct Ear {
        float delay = 1.0f, targetDelay = 1.0f; // samples; it glides, so a move doesn't click
        float gain = 0.0f, targetGain = 0.0f;
        float pinnaDelay[2] = {0.0f, 0.0f}; // the outer ear's echoes: samples after the sound...
        float pinnaGain[2] = {0.0f, 0.0f};  // ...and how strong (0 = none: speakers, or an echo)
        float shadow = 1.0f, targetShadow = 1.0f; // Brown-Duda alpha: < 1 in the head's shadow
        float low = 1.0f;                         // low-pass coefficient: walls, air, from behind
        Shelf shelf;
        Filter filter;
    };
    struct Pad {
        PadSettings settings;
        std::vector<float> line; // the pad's sound as it left it, for every path to read back
        int quiet = 0;           // samples since it last sent anything
        bool asleep = true;      // quiet for longer than any path: nothing to do
        int paths = 0;
        std::array<std::array<Ear, 2>, 1 + room::kWalls> ears{}; // [path][left, right]
        float reverbDelay = 1.0f, reverbSend = 0.0f;
        bool primed = false; // its paths have been set once (they glide from then on)
    };

    void update() noexcept;
    void updatePad(Pad& pad) noexcept;
    float read(const std::vector<float>& line, int mask, float position) const noexcept;

    double sampleRate_ = 48000.0;
    RoomSettings settings_;
    bool dirty_ = true;
    std::array<Pad, kNumPads> pads_{};
    std::array<std::array<float, kMaxBlock>, kNumPads> buses_{};
    int mask_ = 0;    // pad line length - 1 (a power of two)
    int write_ = 0;   // where the next sample goes, in every pad line
    int longest_ = 0; // samples: the longest delay read back

    // The reverb: a feedback delay network of 8 lines.
    static constexpr int kLines = 8;
    std::array<std::vector<float>, kLines> lines_;
    int lineMask_ = 0;
    int lineWrite_ = 0;
    std::array<float, kLines> length_{}, targetLength_{}, loop_{};
    std::array<Filter, kLines> damping_{};
    std::array<float, kMaxBlock> reverbIn_{};
    float reverbInGain_ = 0.0f, reverbOut_ = 0.0f, reverbOutNow_ = 0.0f;
    int reverbQuiet_ = 0;
    bool reverbAsleep_ = true;
};

} // namespace totem
