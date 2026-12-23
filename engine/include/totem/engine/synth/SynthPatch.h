#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace totem {

// A percussion instrument drawn as a diagram: nodes (things that sense, strike, vibrate or shape
// sound) and the links between them. This is the editable description, for the control thread and
// the GUI. compilePatch() turns it into the SynthProgram that the audio thread plays.
//
// What can be linked to what:
//   Trigger  a strike sets something off        (Strike -> Striker, Noise, Envelope)
//   Control  a changing value moves a setting   (Finger position -> any setting of any node)
//   Trigger  also Strike -> Jingles: the hit jolts the tambourine's frame
//   Sound    also into Jingles: a force in newtons that shakes the frame (a Scraper's Slip)
//   Trigger  also Strike -> Swing: the hit tilts the cymbal on its stand
//   Contact  something touches something        (Striker, Muting Hand, Force Input, Stop, Scraper -> Head, Bar, Cymbal)
//   Sound    audio                              (Head -> Tube -> Output)
// Links may form a circle only through a Control link: the nodes are calculated in the order the
// other links give, and a Control link that comes back from a node calculated later reads its value
// from the block before (kBlock samples, a third of a millisecond). A hi-hat's top cymbal rocking
// onto the bottom one is such a circle: Stop -> Cymbal -> Swing -> (its Drop) -> Stop.

inline constexpr int kMaxPatchNodes = 24;
inline constexpr int kMaxPatchLinks = 48;
// Room for each node's settings, kept fixed so the audio thread never allocates; the edit pages
// show any number of them, 8 to a page.
inline constexpr int kMaxNodeParams = 32;
inline constexpr int kMaxNodeOutputs = 3;
inline constexpr int kMaxContacts = 4; // things touching one Head or Bar

enum class NodeType : std::uint8_t {
    // What the player does
    Strike,      // a hit on the pad, with its velocity
    Finger,      // the striking finger: position on the strip and contact size
    RestingHand, // the other fingers lying on the strip
    Pressure,
    Side, // side to side motion
    Pedal, // the foot on a hi-hat pedal, lifted by a finger on the lowest part of the strip (see DrumMachine)
    Scrape, // a pressed finger dragged along the strip: how fast and firmly, and where
    // Moving values
    Random, // a new value at every strike
    Lfo,
    Envelope,
    // Things that touch
    Striker,    // a hand, stick or mallet thrown at a Head or Bar
    MutingHand, // a hand that dampens it
    ForceInput, // a measured force, e.g. from an electronic mallet
    Stop,       // something the body rests on or clashes with: the bottom cymbal of a hi-hat
    Scraper,    // something dragged over the surface: its grit makes a noise
    // Things that vibrate or make noise
    Head, // drum skin
    Bar,  // marimba bar
    Cymbal,
    Tube, // air in a tube, drum shell or cavity
    Noise,
    Rattle, // buzzes while the sound it hears is loud enough: snare wires
    Jingles, // a tambourine's jingles, thrown about in their slots as the frame moves
    Swing,   // a cymbal rocking on its stand: its sound swells as it tilts towards you and away
    // Sound shaping
    Filter,
    Drive,
    Output,
    Count
};

enum class PortKind : std::uint8_t { Trigger, Control, Contact, Sound };

struct ParamInfo {
    const char* name;
    const char* unit;
    float min;
    float max;
    float initial;
    bool logarithmic;
    bool whole = false; // a count (slots, rows): toValue() gives whole numbers only

    // Settings are stored, and moved by links, as 0..1 ("normalised").
    float toValue(float normalised) const noexcept;
    float toNormalised(float value) const noexcept;
};

struct OutputInfo {
    const char* name;
    PortKind kind;
};

struct NodeInfo {
    const char* name;
    std::span<const ParamInfo> params;
    std::span<const OutputInfo> outputs;
    bool triggerIn = false;
    bool contactIn = false;
    bool soundIn = false;
};

const NodeInfo& nodeInfo(NodeType type) noexcept;

struct PatchNode {
    std::uint16_t id = 0;
    NodeType type{};
    std::array<float, kMaxNodeParams> params{}; // normalised
    float x = 0.0f;                             // place in the diagram, 0..1
    float y = 0.0f;
};

struct PatchLink {
    std::uint16_t from = 0;
    std::uint8_t fromOutput = 0;
    std::uint16_t to = 0;
    std::uint8_t toParam = 0; // Control links only: the setting it moves
    // Control: how far the setting moves (normalised, -1..1). Sound: gain. Trigger: strength.
    float amount = 1.0f;
};

struct SynthPatch {
    std::string name;
    std::vector<PatchNode> nodes;
    std::vector<PatchLink> links;

    // Adds a node with its initial settings. Returns its id, or 0 if the patch is full.
    std::uint16_t addNode(NodeType type, float x = 0.0f, float y = 0.0f);
    void removeNode(std::uint16_t id); // and its links
    PatchNode* findNode(std::uint16_t id) noexcept;
    const PatchNode* findNode(std::uint16_t id) const noexcept;
    const PatchNode* findType(NodeType type) const noexcept; // the first one

    // A setting in its real unit (Hz, s, ...).
    void set(std::uint16_t id, int param, float value);
    float get(std::uint16_t id, int param) const;

    // Adds the link if it is allowed. Otherwise returns false and says why.
    bool connect(const PatchLink& link, std::string& error);
};

// Whether `link` may be added to `patch`.
bool canConnect(const SynthPatch& patch, const PatchLink& link, std::string& error);

// Whether `link` comes from a Control output (and so may close a circle).
bool isControlLink(const SynthPatch& patch, const PatchLink& link) noexcept;

// Setting numbers.
namespace param {
namespace lfo { enum { Rate }; }
namespace envelope { enum { Attack, Decay }; }
// Striker: a hand, stick or mallet thrown at the body.
//   Hardness, Weight, Position, Width, Damping, Speed, Edge: the strike itself
// A stick held loosely bounces off the head, falls back and hits it again, as long as the hand stays
// down near the head; lifted, it is carried away and stops. The bounces come from the strike: a
// faster one bounces back higher and goes on longer; each one takes energy out (the head, Damping,
// the grip), so they come quicker and softer until the stick lies on the head.
//   Grip   0 = held loosely: it swings freely between the fingers and bounces on .. 1 = held tight:
//          the swing is held back, it hardly leaves the head, and dragged it scrapes
//   Hand   0 = lifted (the stick leaves the head after the strike, as a plain throw) .. 1 = down
//          near the head (link the Finger's Down here). Down, the stick rests on the head even
//          without a strike, so it can be dragged
//   Press  how hard the hand pushes down, as if the fulcrum came nearer the head: shorter, faster
//          bounces (a buzz), pressed further into the head when it settles (link Pressure here)
//   Drag   dragged over the head (link the Scrape node's Amount here): a loosely held stick catches
//          on the surface and hops along it; held tight it stays down and scrapes
// Its Lift output is how much of the time the stick is off the head, 0 = lying on it .. 1 = away
// (link it to a Scraper's Lift, so the stick only scrapes while it touches); its Height output how
// high its tip is off the head, in metres (for drawing).
namespace striker { enum { Hardness, Weight, Position, Width, Damping, Speed, Edge, Grip, Hand, Press, Drag }; }
namespace hand { enum { Position, Amount, Width }; }
namespace force { enum { Strength, Position, Width }; }
// Stop: the bottom cymbal of a hi-hat (see the Stop node).
//   Open      0 = pressed firmly together, 0.6 = just touching, 1 = Gap apart (link the Pedal here)
//   Gap       how far apart they are fully open
//   Hardness  how short a clash is: soft .. metal on metal
//   Damping   how firmly pressing together chokes the body
//   Speed     the fastest it closes or opens
//   Position, Width  where it touches the body (1 = the edge)
//   Cup       the air between the two cymbals, as they come together: it damps the low, round modes
//             (squeezed out of the narrowing gap), traps the sound off the body's underside, which
//             rings in the gap and leaks out muffled through the slit at the rim, and fills out the
//             lows (the bottom cymbal stops the underside's sound cancelling the top's). 0 = none;
//             it grows steeply as the gap closes below a millimetre or so
//   Tilt      mm the body's rim dips towards it as the body rocks (link a Swing's Drop here): a
//             rocking top cymbal clashes on the bottom one
// Its Gap output is the gap between them now, 0..1 for 0..kGapOutMm (pressed together: 0): link it
// to a Swing's Gap, so the rocking top cymbal is stopped by the bottom one.
namespace stop {
enum { Open, Gap, Hardness, Damping, Speed, Position, Width, Cup, Tilt };
inline constexpr float kGapOutMm = 20.0f;
} // namespace stop
// Pedal: the foot resting on a hi-hat pedal, holding it down. A finger on the lowest part of the
// strip (Zone) lifts it: the higher, the further. Let go, the foot falls back under its own
// weight, gathering speed, in Drop. Its Down output is 1 = all the way down .. 0 = up.
//   Zone  the share of the strip, from the bottom, that is the pedal
//   Drop  how long the foot takes to fall back from all the way up
namespace pedal { enum { Zone, Drop }; }
// Scraper: something dragged over the surface, a finger, a stick or a brush. The surface's grit
// knocks it, grain after grain, and each knock pushes the body where it touches.
//   Drag      how fast and firmly it is dragged, 0 = not at all (link the Scrape node's Amount here)
//   Position  where it touches (link the Scrape node's Position here)
//   Level     how loud the scraping is: 0 = silent
//   Grain     grains per second at the fastest drag: low is coarse (separate ticks), high is fine (a hiss)
//   Hardness  how sharp each knock is: soft and dull .. hard and bright
//   Width     of the touching part: a wide one can't excite waves narrower than itself
//   Ridges    0 = grit at random, 1 = evenly spaced ridges (a pitched zip, as on a lathed cymbal)
//   Stickiness  0 = it slides smoothly (grit only); higher, it sticks to the surface, drags it along
//             until it pulls back, slips, and sticks again: at the body's own pitch, a moan, a squeal,
//             the held tone of a bow. Its Slip output is the friction force in newtons (one block
//             late): linked to Jingles, the slips shake them (a tambourine's thumb roll)
//   Lift      0 = on the surface .. 1 = off it: no grit, no friction (link a Striker's Lift here: a
//             stick bouncing along scrapes only while it touches)
namespace scraper { enum { Drag, Position, Level, Grain, Hardness, Width, Ridges, Stickiness, Lift }; }
namespace body { enum { Pitch, Decay, HighDamping, Weight, Centre, Overtones, Tension, Glide }; } // Head, Bar, Cymbal
// A Cymbal's own settings after the shared five. Both make a hard hit less bell-like (experiments):
//   Cascade   energy leaks from the low modes into the high ones as noise, the faster the harder it rings
//   Wander    the high modes' pitches drift a little, so each rings over a band instead of at a
//             pitch, and the noise in them blends instead of ringing as tones
//   Wash decay  the longest the modes above the cascade's split ring, so the noise in them blends
//               into smooth noise instead of ringing as tones (1000 ms: no limit). They are heard
//               louder the sooner they die (and the whole cymbal quieter, to stay as loud as
//               other instruments)
// With Cascade on, the low modes only hold the energy, and are heard much quieter.
// A Cymbal has two sound outputs: Sound, the wash (the modes from 8 times its pitch up, where the
// Cascade's noise goes: the crash and the sizzle), and Tone, the low modes, which ring as notes. Each
// can have its own Output (its own level), or go through its own Filter or Drive.
namespace cymbal { enum { Cascade = param::body::Centre + 1, Wander, WashDecay }; }
namespace tube { enum { Pitch, Decay, Overtones, Shape, FollowPitch }; }
namespace noise { enum { Attack, Decay, Tone, Focus }; }
namespace rattle { enum { Tone, Focus, Gap, Release }; }
// Jingles: pairs of metal discs on pins in slots round a tambourine's frame. The hand holds the
// frame (Hand: where it is, moved by side motion); the discs slide on their pins, so they only
// move when the frame speeds up or slows down faster than they grip their pins, and clash with
// each other and the ends of the slots. Each clash rings the two discs.
//   Tone   the main pitch of the discs (each pair a little different)
//   Ring   how long a disc rings after a clash
//   Slots  per row; Rows 1 or 2 (a second row, staggered)
//   Gap    how far a pair can slide in its slot
//   Jolt   how fast a hit on the pad throws the frame
//   Choke  fingers holding the jingles: they ring shorter and hardly move
namespace jingles { enum { Tone, Ring, Slots, Rows, Gap, Hand, Jolt, Choke }; }
// Swing: a cymbal rocking on its stand after a hit. The cymbal's sound is linked through it, and
// swells as its face tilts towards the listener and fades as it tilts away (the highs most: a
// large plate beams them out of its face). Its Tilt output is how far it leans towards the listener
// (1 = kShownTilt), for linking or drawing; its Drop output how far its rim dips at the lowest point,
// 0..1 for 0..stop::kGapOutMm (link it to a Stop's Tilt).
// The stand is a little stiffer one way than the other, so the cymbal wobbles: the swell comes and
// goes slowly as well.
//   Rate      how many times a second it rocks
//   Decay     how long it keeps rocking (until it is 60 dB smaller)
//   Kick      degrees a full-strength hit at the edge tilts it
//   Depth     how much the sound swells with the tilt: 0 = not at all
//   Position  where the hit lands, 0 = the bell (hardly tilts it) .. 1 = the edge (link Finger here)
//   Hold      a hand holding the cymbal: it stops rocking, and hits hardly tilt it (link Pressure here)
//   Clash     on (1): its rim can't dip further than Gap; it bounces off what is there (a hi-hat's
//             top cymbal rocking onto the bottom one). Off (0): it rocks freely
//   Gap       mm below the rim to what it rocks onto (link a Stop's Gap output here). At 0 the two
//             are together: it is held flat, whether Clash is on or off
//   Radius    of the cymbal: how far its rim dips as it tilts
namespace swing {
enum { Rate, Decay, Kick, Depth, Position, Hold, Clash, Gap, Radius };
inline constexpr float kShownTilt = 30.0f; // degrees at a Tilt of 1
} // namespace swing
namespace filter { enum { Cutoff, Resonance, Shape }; }
namespace drive { enum { Amount }; }
namespace output { enum { Level, Pan }; }
} // namespace param

// --- Ready-made instruments ---
SynthPatch makeHandDrum();
SynthPatch makeTablaDayan(); // the small, right-hand tabla: harmonic overtones
SynthPatch makeTablaBayan(); // the large, left-hand tabla: press the pad to bend the pitch up
SynthPatch makeSnare();
SynthPatch makeMarimba(); // pad pitch 0 = C4
SynthPatch makeRockKick(); // 22", pillow, ported front head: short and punchy
SynthPatch makeJazzKick(); // 18", open, both heads whole: tonal, rings
SynthPatch makeHiHat();   // the lowest third of the strip is the pedal
// Crash cymbals: the strip runs from the bell to the edge, pressing chokes them, and they rock on
// their stands.
SynthPatch makeThinCrash();   // 16", thin: quick, dark and short
SynthPatch makeMediumCrash(); // 18", medium: brighter, louder, a longer wash
// Tambourines: side motion shakes them, the strip is where the hand lands (centre to rim),
// pressing chokes the jingles.
SynthPatch makeTambourine();           // 10", a head, one row of jingles
SynthPatch makeTambourineDouble();     // 10", a head, two rows
SynthPatch makeTambourineHeadless();   // a ring with a grip, one row
SynthPatch makeTambourineHeadlessDouble();

} // namespace totem
