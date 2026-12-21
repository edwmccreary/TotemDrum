#pragma once

#include "totem/engine/synth/SynthPatch.h"

#include <array>
#include <cstdint>

namespace totem {

namespace synth {
inline constexpr int kMaxModes = 96;
}

inline constexpr int kMaxViewBodies = 2;
inline constexpr int kMaxJingles = 48; // discs: 12 slots x 2 rows x a pair

// A picture of what one pad's instrument is doing right now, for drawing it. The audio thread
// writes one every few milliseconds (see Engine::readInstrumentView); plain data, copied whole.

struct NodeView {
    std::uint16_t id = 0;
    NodeType type{};
    std::uint16_t touches = 0; // Striker, Muting Hand, Force Input, Stop: the body it touches, 0 = none
    std::uint16_t hears = 0;   // the node its first sound link comes from, 0 = none
    std::array<float, kMaxNodeParams> params{}; // normalised 0..1, with the links applied
    // Its control outputs (Finger, Pressure, LFO, ...). Stop: the gap right now in mm (below 0 it
    // presses in), and how firmly it presses, 0..1.
    std::array<float, kMaxNodeOutputs> control{};
    float level = 0.0f;         // how loud its sound is lately: the loudest, falling away over ~20 ms (Stop: its clash, N)
    std::uint32_t strikes = 0;  // times it has been set off by a strike
    float velocity = 0.0f;      // of the latest of those, 0..1
    bool touching = false;      // a Striker in contact right now
};

struct BodyView { // a Head, Bar or Cymbal
    std::uint16_t id = 0;
    NodeType type{};
    int modes = 0;
    float pitch = 0.0f; // Hz of its lowest mode right now, with the pad's pitch and the Tension bend
    float bend = 0.0f;  // semitones the Tension raises the pitch by right now
    std::array<float, synth::kMaxModes> amplitude{}; // how fast each mode moves at its fastest, m/s
    std::array<float, synth::kMaxModes> ratio{};     // its frequency / pitch
};

// A tambourine's jingles and its frame. Disc d of slot s in row r is number (r * slots + s) * 2 + d.
// Along the frame's axis, positive is the way a hit throws it.
struct JinglesView {
    std::uint16_t id = 0; // the Jingles node, 0 = none
    int slots = 0;        // per row
    int rows = 0;
    float gap = 0.0f;          // mm a pair can slide in its slot
    float hand = 0.0f;         // mm: where the hand is, along the frame's axis (side motion moves it)
    float frame = 0.0f;        // mm: where the frame is (it follows the hand, a hit throws it)
    float acceleration = 0.0f; // m/s^2 of the frame, the strongest since the last view (with its sign)
    float choke = 0.0f;        // 0..1
    std::array<float, kMaxJingles> place{}; // where each disc is in its slot, 0..1 along the axis (a pair's first disc is the lower)
    std::array<float, kMaxJingles> ring{};  // how loudly each disc rings (the speed of a clash that would ring it so, m/s)
    std::array<float, kMaxJingles> hit{};   // the hardest clash since the last view, m/s
};

struct InstrumentView {
    int pad = -1;               // the pad struck last (by the player or the sequencer), -1 = none yet
    std::uint32_t hits = 0;     // strikes on any pad so far
    float velocity = 0.0f;      // of the latest
    bool synth = false;         // the pad plays a calculated instrument, described below
    float semitones = 0.0f;     // its pitch, as played
    int nodeCount = 0;
    std::array<NodeView, kMaxPatchNodes> nodes{};
    int bodyCount = 0;
    std::array<BodyView, kMaxViewBodies> bodies{};
    JinglesView jingles;

    const NodeView* node(std::uint16_t id) const noexcept {
        for (int i = 0; i < nodeCount; ++i)
            if (nodes[static_cast<std::size_t>(i)].id == id)
                return &nodes[static_cast<std::size_t>(i)];
        return nullptr;
    }
};

// The shapes of the modes, for drawing a body's vibration from BodyView::amplitude.
namespace synth {

// Places on the strip run from the far end of the strip's line through the body (-1) to the other (1).
// On a Head the strip lies along a diameter and stops short of the rim, at this fraction of the radius.
inline constexpr float kStripRadius = 0.85f;

int modeCount(NodeType body) noexcept; // Head, Bar or Cymbal
float stripRadius(NodeType body) noexcept; // Head (kStripRadius) or Cymbal (1: to the edge)

// Head, Cymbal: mode k at `radius` (0 = centre, 1 = rim) and `angle` (radians from the strip's line,
// towards its top end) moves by modeRadial(body, k, radius) * cos(modeLines(body, k) * angle).
int modeLines(NodeType body, int mode) noexcept; // straight still lines through the centre
float modeRadial(NodeType body, int mode, float radius) noexcept; // slow: for building tables

// Along the strip's line: kMaxModes values.
void modeShapesAt(NodeType body, float place, float* out) noexcept;

} // namespace synth

} // namespace totem
