#pragma once

#include "totem/app/Canvas.h"
#include "totem/engine/synth/InstrumentView.h"

#include <array>
#include <cstdint>
#include <vector>

namespace totem::app {

struct TouchPadState;

// The left half of the main and edit screens: a live picture of the instrument on the pad struck
// last (in edit mode, the pad being edited), seen from above. Where it has one, the instrument from
// the side stands in a column on the right of it, and the cards in a row underneath.
//
//   Head / Bar     every point coloured by how it moves: warm (red -> yellow) moving up, cool
//                  (violet -> cyan) moving down, brighter the faster, black where it is still.
//                  Shown in slow motion: the real shapes and how they die away, but turning far
//                  slower than they sound. Size from Pitch, rim thickness from Weight, rim colour
//                  from Pitch; the rim flashes when Tension bends the pitch up.
//   Decay ring     around the outside: drains as the sound dies away by 60 dB.
//   Strip line     where the touch strip lies across the instrument (moves with Centre).
//   Striker        appears at each strike, where it lands. Shape and colour from Hardness (soft =
//                  round and orange, hard = pointed and blue-white), size from Weight, footprint
//                  from Width, motion trail and flash from Speed and velocity, bounce or blurred
//                  sinking from Damping, tilt from Edge.
//   Muting hand    a soft lavender shape: size from Width, how solid from Amount.
//   Pressure       a magenta glow around the last strike while the pad is pressed.
//   Side motion    the whole instrument shifts left and right.
//   Tube           a ring around a Head (a pipe under a Bar) glowing with its own sound; colour
//                  from its pitch, inner rings from Overtones, a solid floor when closed (Shape 0).
//   Rattle         wires across the head that shimmer as they buzz, their shadow as far below as
//                  the Gap; colour from Tone.
//   Noise          sparks at the strike: colour from Tone, streaks instead of dots with Focus.
//   Cymbal         drawn like a Head, with its bell in the middle and the strip from the bell to
//                  the edge. A Rattle hearing it glints across it as it shimmers.
//   Crash          (a Cymbal with a Swing) a second Cymbal is its bell: it glows gold in the middle
//                  as it rings. On the right, the crash from the side on its stand: leaning as the
//                  swing says (towards you on the left, with a fading trail of where it was), bending
//                  as it vibrates, the stick coming down where the strip says, the hand on it while
//                  the pad is pressed, and the sound beaming out of its face, stronger the more it
//                  faces you; and how far it leans.
//   Stop (hi-hat)  the bottom cymbal shows beside the top one, as far out as the cymbals are apart;
//                  pressed together, the rim glows lavender; clashing, the rim sparkles. On the
//                  right, the hi-hat from the side: the gap opening and closing, the pedal with the
//                  foot resting on it and the finger lifting it, and a gauge of the pedal part of the strip.
//   Two heads      (a kick: the second Head hears the first) on the right, the drum from the side:
//                  the pedal swinging the beater into the batter head where the strip says and
//                  back, held against it while buried; both heads bending as they vibrate (the
//                  front one moved by the air inside), the air glowing with the shell's sound, a
//                  port hole in the front head when the shell is open (Tube Shape), and the
//                  pillow resting against the batter head when a wide Muting Hand touches it.
//   Tambourine     (a Jingles node) seen from above: the skin (headed, vibrating like a Head) or the
//                  open ring with its handle (headless, the frame glowing when knocked); the frame
//                  with its slots, and the jingles in them: brass or steel discs glowing as they
//                  ring, a halo while they ring, rays at each clash, lavender while the fingers
//                  choke them; the hand holding the frame at the bottom; a draining ring for how
//                  the jingles die away. The frame grows a little as it moves towards you. On the
//                  right, the tambourine from the side, larger than life: the arm moving it (where
//                  the side motion puts the hand) and the frame following a little behind, with a
//                  trail; the frame's acceleration as an arrow; the slots on the near side with
//                  the discs sliding in them, flashing as they clash; the other hand hitting it
//                  where the strip says; and a gauge of the pad's side motion.
//   Filter, Drive, Output, LFO, Envelope, Random: small cards underneath with their curves.
//
// A sample pad shows its touch strip as a box: fingers on it, pressure as colour and brightness,
// side motion as the box moving, and a flash at each strike.
class InstrumentVisual {
public:
    // `touch`: the touch pad of the pad shown, as the player is touching it (nullptr = none).
    // `area`: where on the canvas (the screen, 800 x 480) to draw it.
    void draw(Canvas& canvas, const InstrumentView& view, const TouchPadState* touch, double seconds,
              Rect area = {0.0f, 0.0f, 400.0f, 480.0f});

private:
    struct Strike {
        std::uint16_t striker = 0;
        double at = 0.0;          // seconds
        float velocity = 0.0f;
        std::array<float, kMaxNodeParams> params{}; // as it struck: followed for a short while
        Vec2 point;               // where it landed
    };
    struct Spark {
        Vec2 position, velocity;
        float life = 0.0f; // seconds left
        float hue = 0.0f;
        bool streak = false;
    };
    // Where the instrument is on the screen and which way its strip runs.
    struct Layout {
        Vec2 centre;
        float radius = 0.0f;  // Head
        float halfLength = 0.0f, halfWidth = 0.0f; // Bar
        bool bar = false;
        bool cymbal = false;
        Vec2 axis{0.0f, -1.0f}; // towards the top of the strip
        float stripScale = 0.0f; // pixels per unit of place
    };

    void buildHeadTables(NodeType type); // Head or Cymbal
    void buildBarTables();
    void track(const InstrumentView& view, double seconds, float dt);
    // Where the parts of the picture go in the area: the view from above, the column beside it (with
    // the instrument from the side) and the row of cards underneath.
    struct Zones {
        Rect main, side, cards;
    };
    static Zones zones(const InstrumentView& view, Rect area, bool side);
    void drawSynth(Canvas& screen, const InstrumentView& view, const TouchPadState* touch, double seconds, float dt,
                   Rect area);
    void drawSample(Canvas& screen, const InstrumentView& view, const TouchPadState* touch, double seconds, Rect area);
    void drawHead(Canvas& canvas, const InstrumentView& view, const BodyView& body, const Layout& layout);
    void drawBar(Canvas& canvas, const InstrumentView& view, const BodyView& body, const Layout& layout);
    void drawRim(Canvas& canvas, const InstrumentView& view, const BodyView& body, const Layout& layout);
    void drawDecay(Canvas& canvas, const BodyView& body, const Layout& layout);
    void drawTube(Canvas& canvas, const InstrumentView& view, const NodeView& tube, const Layout& layout, int index);
    void drawRattle(Canvas& canvas, const NodeView& rattle, const Layout& layout);
    void drawShimmer(Canvas& canvas, const InstrumentView& view, const NodeView& rattle, const Layout& layout);
    void drawUnderCymbal(Canvas& canvas, const NodeView& stop, const Layout& layout);
    void drawCymbalMarks(Canvas& canvas, const Layout& layout);
    void drawStopContact(Canvas& canvas, const InstrumentView& view, const NodeView& stop, const Layout& layout);
    void drawHiHatSide(Canvas& canvas, const InstrumentView& view, const BodyView& body, const NodeView& stop,
                       const NodeView* swing, const TouchPadState* touch, float top, float bottom);
    void drawBell(Canvas& canvas, const BodyView& bell, const Layout& layout);
    float bellGlow(const BodyView& bell) const;
    void drawCrashSide(Canvas& canvas, const InstrumentView& view, const BodyView& body, const BodyView* bell,
                       const NodeView& swing, double seconds, float top, float bottom);
    void drawKickSide(Canvas& canvas, const InstrumentView& view, const BodyView& batter, const BodyView& front,
                      const Layout& layout, double seconds, float top, float bottom);
    void drawTambourine(Canvas& canvas, Canvas& sideCanvas, const InstrumentView& view, const TouchPadState* touch,
                        double seconds, float dt);
    void drawTambourineSide(Canvas& canvas, const InstrumentView& view, const TouchPadState* touch, double seconds,
                            float top, float bottom);
    void drawHand(Canvas& canvas, const InstrumentView& view, const NodeView& hand, const Layout& layout);
    void drawScrape(Canvas& canvas, const InstrumentView& view, const Layout& layout, double seconds);
    void drawStrikes(Canvas& canvas, const InstrumentView& view, const Layout& layout, double seconds);
    void drawPressure(Canvas& canvas, const InstrumentView& view, const Layout& layout);
    void drawNoise(Canvas& canvas, const InstrumentView& view, float dt);
    void drawCards(Canvas& screen, const InstrumentView& view, double seconds, Rect row);
    float placeOf(const InstrumentView& view, float position) const;
    Vec2 stripPoint(const InstrumentView& view, const Layout& layout, float position) const;
    float referenceSpeed(const InstrumentView& view, const BodyView& body) const;
    float random() noexcept; // 0..1

    // Head: a disc of rings x spokes, and the shape of each mode on it.
    static constexpr int kRings = 28;
    static constexpr int kSpokes = 96;
    static constexpr int kMaxLines = 32;
    bool headReady_ = false;
    NodeType headType_ = NodeType::Head;
    std::vector<float> radial_;  // [ring][mode]
    std::vector<float> angular_; // [spoke][lines]
    std::array<int, synth::kMaxModes> lines_{};
    std::vector<std::uint16_t> headTriangles_;
    // Bar: slices along its length.
    static constexpr int kSlices = 96;
    bool barReady_ = false;
    std::vector<float> barShapes_; // [slice][mode]
    std::vector<std::uint16_t> barTriangles_;
    std::vector<Vec2> barOutline_;
    // Cymbal from the side: along its diameter.
    bool sideReady_ = false;
    std::vector<float> sideShapes_; // [slice][mode]
    // A two-headed drum from the side: across a whole diameter of a Head.
    bool kickReady_ = false;
    std::vector<float> kickShapes_; // [slice][mode]
    std::array<float, synth::kMaxModes> frontPhase_{}; // slow motion of the second head
    // A tambourine: each disc's flash after a clash, the loudest the jingles were lately, and where
    // the frame was over the last moments (seconds, mm).
    std::array<float, kMaxJingles> flash_{};
    float jinglePeak_ = 0.0f;
    std::vector<std::pair<double, float>> frameTrail_;
    // A crash: how far it leaned over the last moments (seconds, degrees).
    std::vector<std::pair<double, float>> tiltTrail_;
    struct ScrapeMark {
        double at;  // seconds
        Vec2 point;
        float drag; // 0..1
    };
    std::vector<ScrapeMark> scrapeTrail_; // where the scraper has been lately
    std::vector<Vec2> points_;
    std::vector<Colour> colours_;

    // Slow motion: each mode turns at its own speed, from the moment it was struck.
    std::array<float, synth::kMaxModes> phase_{};
    std::array<float, synth::kMaxModes> direction_{}; // +1 or -1: the way each mode set off
    std::uint16_t bodyId_ = 0;
    std::vector<std::pair<std::uint16_t, std::uint32_t>> strikeCounts_; // per striker: strikes seen
    std::vector<Strike> strikes_;
    float peakEnergy_ = 0.0f; // of the body since its last strike
    float tensionGlow_ = 0.0f;
    Vec2 lastStrike_{};
    bool haveStrike_ = false;
    std::vector<Spark> sparks_;

    int pad_ = -1;
    std::uint32_t hits_ = 0;
    double hitAt_ = -10.0; // seconds
    float hitVelocity_ = 0.0f;
    double lastSeconds_ = -1.0;
    std::uint32_t random_ = 0x1234567u;
};

} // namespace totem::app
