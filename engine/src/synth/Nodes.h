#pragma once

#include "ModeTable.h"
#include "totem/engine/synth/SynthProgram.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <memory>
#include <vector>

// The moving parts of a SynthProgram. Audio thread, except for building them.
//
// Sound is calculated in blocks of up to kBlock samples, node by node, each after the nodes it
// listens to. Settings and controls are updated once per block.
namespace totem::synth {

inline constexpr int kBlock = 16;

// State variable filter that stays stable while it is being moved.
struct Svf {
    float g = 0.1f, k = 1.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float s1 = 0.0f, s2 = 0.0f;

    void set(float hz, float q, double rate) noexcept {
        g = std::tan(static_cast<float>(3.14159265358979 * std::min(static_cast<double>(hz) / rate, 0.45)));
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    struct Out {
        float low, band, high;
    };
    Out next(float x) noexcept {
        const float v3 = x - s2;
        const float v1 = a1 * s1 + a2 * v3;
        const float v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2.0f * v1 - s1;
        s2 = 2.0f * v2 - s2;
        return {v2, k * v1, x - k * v1 - v2};
    }
    void reset() noexcept { s1 = s2 = 0.0f; }
};

struct Context {
    int frames = 0;
    double sampleRate = 48000.0;
    const SynthProgram::RenderParams* pad = nullptr;
    const float* force = nullptr;
    bool struck = false; // a hit at the start of this block
    float velocity = 0.0f;
};

class Node {
public:
    explicit Node(const PatchNode& node);
    virtual ~Node() = default;
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    // One block: settings, trigger, sound input, then the node's own work.
    void run(const Context& c) noexcept;

    virtual void silence() noexcept {}
    virtual void adopt(const Node&) noexcept {} // same id and type
    virtual bool sounding() const noexcept { return false; }

    const std::uint16_t id;
    const NodeType type;

    // What the node puts out.
    std::array<float, kMaxNodeOutputs> control{};
    std::array<std::array<float, kBlock>, kMaxNodeOutputs> sound{};

    // Links into the node.
    struct ControlLink {
        const float* source;
        int param;
        float amount;
    };
    struct SoundLink {
        const float* source;
        float amount;
    };
    std::vector<ControlLink> controlLinks;
    std::vector<SoundLink> soundLinks;
    float triggerAmount = 0.0f; // 0 = not linked to Strike

    // For drawing the instrument (see InstrumentView).
    float normalisedSetting(int p) const noexcept; // with the links applied
    std::uint32_t strikes = 0;    // times trigger() was called
    float strikeVelocity = 0.0f;  // of the latest
    float loudest = 0.0f;         // of sound output 0; kept by SynthProgram while it is watched
    std::uint16_t hears = 0;      // where its first sound link comes from

protected:
    virtual void settingsChanged(const Context&) noexcept {}
    virtual void trigger(float /*velocity*/, const Context&) noexcept {}
    virtual void process(const Context& c) noexcept = 0;

    float setting(int p) const noexcept { return value_[static_cast<std::size_t>(p)]; } // real unit
    std::array<float, kBlock> in_{}; // sum of the sound links

private:
    const NodeInfo& info_;
    std::array<float, kMaxNodeParams> base_;       // normalised, as edited
    std::array<float, kMaxNodeParams> normalised_; // with the links applied
    std::array<float, kMaxNodeParams> value_{};
    double preparedRate_ = 0.0; // sample rate settingsChanged() last saw
};

class ModalBody;

// Something that can touch a ModalBody.
class Toucher : public Node {
public:
    using Node::Node;
    virtual bool pushes() const noexcept { return true; } // or only dampens
    // True if it may push on the body during this block.
    virtual bool touching() const noexcept { return false; }
    // Called by the body for every sample while touching(): `free` is where the touched spot
    // would be without the push, and `compliance` how far it moves by the next sample per newton.
    virtual float push(int /*frame*/, float /*free*/, float /*compliance*/) noexcept { return 0.0f; }
    // How firmly it dampens the body, 0..1.
    virtual float dampingAmount() const noexcept { return 0.0f; }
    // It may push steadily, holding the body bent (see ModalBody's steady offset).
    virtual bool holds() const noexcept { return false; }
    // How much it cups the air against a Cymbal's underside, 0..1 (a Stop: see param::stop::Cup).
    virtual float cupping() const noexcept { return 0.0f; }
    // Pressed into the body, and staying there when the program goes quiet (a Stop).
    virtual bool pressing() const noexcept { return false; }

    float position() const noexcept { return position_; }
    float width() const noexcept { return width_; }
    // False: the position matters only for a short while after a strike, see ModalBody.
    virtual bool followsPosition() const noexcept { return true; }
    virtual bool takeStrikeStart() noexcept { return false; }
    ModalBody* body = nullptr;

protected:
    float position_ = 0.5f;
    float width_ = 0.0f;
};

// A vibrating object, calculated as a set of modes. Each mode is a point turning around a circle
// that shrinks: its horizontal position is the mode's speed, and its vertical one the mode's
// displacement times its angular frequency.
//
// Finger position after the strike: the touch strip reports it some milliseconds after the hit.
// So a strike starts from the last known position, and for kFollowSeconds the body also keeps a
// `shadow`: the same strike with equal strength in every mode. When the position arrives, the
// difference is added from the shadow over a few milliseconds, which ends in exactly the sound of
// a strike at the new position.
class ModalBody final : public Node {
public:
    static constexpr double kFollowSeconds = 0.025;
    static constexpr double kMoveSeconds = 0.003;

    ModalBody(const PatchNode& node, const ModeTable& table);
    void addToucher(Toucher* t);
    float placeOf(float position) const noexcept; // on the strip -> -1..1 from edge to edge
    float mass() const noexcept { return setting(param::body::Weight) * 0.001f; } // kg
    void fillView(BodyView& view) const noexcept;
    void silence() noexcept override;
    void adopt(const Node& old) noexcept override;
    bool sounding() const noexcept override;

protected:
    void process(const Context& c) noexcept override;
    void settingsChanged(const Context&) noexcept override { stale_ = true; }

private:
    using Modes = std::array<float, kMaxModes>;

    struct Contact {
        Toucher* toucher = nullptr;
        Modes gain{};         // how strongly each mode is pushed and felt at the touched spot
        Modes feel{};         // gain / angular frequency: state -> displacement
        float compliance = 0.0f;
        // How far a push of 1 N by each earlier contact moves this one by the next sample. Two stiff
        // contacts that each ignored the other could throw the body between them.
        std::array<float, kMaxContacts> cross{};
        float force = 0.0f; // this sample's push
        bool active = false; // pushing in this block
        float position = -1.0f;
        float width = -1.0f;
        Modes step{};         // gain change per sample while moving to a new position
        int moveSamples = 0;  // left
        // The move corrects a strike just made (the late finger position, see the shadow). Any
        // other move only changes where the pushes from now on land.
        bool correcting = false;
        Modes shadowRe{};
        Modes shadowIm{};
        int followSamples = 0; // left
        // Muting hands: what the damping was calculated for.
        float handAmount = 0.0f;
        float handPosition = 0.0f;
        float handWidth = 0.0f;
    };

    void gainsAt(float position, float width, Modes& out) const noexcept;
    void updateContact(Contact& c, const Context& ctx) noexcept;
    void updateFeel(Contact& c) const noexcept;
    void updateHand(Contact& c) noexcept;
    void updateModes() noexcept;                     // frequency ratios and damping
    void updateTuning(const Context& ctx) noexcept;  // the rest, when the pitch moves
    void updateTension(const Context& ctx) noexcept;
    void runFree(const Context& ctx) noexcept;
    void runTouched(const Context& ctx, bool soundIn) noexcept;
    void blockSteady(const Context& ctx) noexcept;
    void updateNonlinear(const Context& ctx) noexcept; // Cymbal: Cascade, Wash decay, Wander
    void followHeld(const Context& ctx) noexcept;
    void followRest() noexcept;                        // one sample of each
    void cascade() noexcept;
    void wander() noexcept;
    void cupSound(const Context& ctx) noexcept; // Cymbal: the sound cupped by a Stop's air

    const ModeTable& table_;
    int modes_;
    bool tense_; // has Tension and Glide

    // Cymbal only (experiments, see param::cymbal).
    static constexpr int kWanderVoices = 4; // one per lane of Float4
    bool cymbal_;
    bool nonlinear_ = false;   // Cascade or Wander is on
    int lowModes_ = 0;         // Cascade: modes below this give their energy to those above
    float cascadeRate_ = 0.0f; // share of the low modes' energy given per sample, at full strength
    float noiseScale_ = 0.0f;  // turns the energy given into the size of the noise push
    Modes noiseGain_{};        // how the noise pushes each mode: 0 for the low ones
    Modes washBoost_{};        // Wash decay: louder as a mode dies sooner, so what it loses is heard
    // Where each mode is held (both parts of its state), slowly followed: a pressed Stop bends the
    // cymbal, and that bend is not ringing. Cascade and Wander work on the movement around it.
    Modes restRe_{};
    Modes restIm_{};
    float restFollow_ = 0.0f;  // share of the way the rest moves per sample
    Modes heldRe_{};           // where it is held, for sounding() (followHeld): 0 unless it can be pressed
    Modes heldIm_{};
    float wanderDepth_ = 0.0f;  // how far the high modes' pitches drift, as a share of themselves (rms)
    float wanderFollow_ = 0.0f; // of the noises' low-pass, per sample
    float wanderScale_ = 0.0f;  // makes the low-passed noises' mean square 1
    std::array<float, kWanderVoices> wander_{};
    // Cup (see param::stop::Cup): how much a Stop cups the air against it, as the losses were made
    // for, and as the sound is mixed (followed smoothly); and the filters cupping each output.
    float cup_ = 0.0f;
    float cupMix_ = 0.0f;
    struct Cupped {
        std::array<Svf, 2> ring; // the air between the cymbals
        float rim = 0.0f;        // the sound leaking out through the slit
        float low = 0.0f;        // the lows that no longer cancel
    };
    std::array<Cupped, 2> cupped_{};
    Modes wanderSign_{};       // which way each mode drifts with its noise
    Modes wanderAngle_{};      // radians per sample per unit of noise: 0 for the low modes
    std::uint32_t random_ = 0x9E3779B9u;
    std::vector<Contact> contacts_;

    Modes ratio_{}; // frequency / pitch
    Modes loss_{};  // 1/s
    Modes re_{};
    Modes im_{};
    Modes turnRe_{}; // one sample of rotation and decay
    Modes turnIm_{};
    Modes omega_{};
    Modes sound_{}; // table values, less near the top of the audible range
    Modes air_{};
    float pushScale_ = 0.0f; // sample time / mass
    float bend_ = 0.0f;      // semitones the pitch is raised by the movement itself
    float pitch_ = -1.0f;    // semitones the coefficients were made for
    bool stale_ = true;
    // Something pressing steadily (a Stop, a Force Input) holds the body bent. The way the modes are
    // stepped turns that into a small steady offset in the sound: filtered out, below the pitch.
    bool pressed_ = false;
    std::array<float, 2> steadyIn_{}, steadyOut_{};
};

// A hand, stick or mallet thrown at the body (see param::striker). Lifted, it is a weight thrown
// once: it touches, is pushed back, and flies off. With the Hand down it is a stick in a hand held
// near the head: its tip swings about the fulcrum as a weight on a spring (kLooseRate a second, up
// to kPressedRate with Press: the fulcrum nearer the head), pulled into the head by its own weight
// and the hand's push (kFall, kPush), and held back by the grip (damping from kLoosest to
// kTightest). So after the strike it falls back, hits again a little slower, and so on,
// quicker and softer each time, until it lies on the head. Down without a strike it is laid on the
// head, at rest. Lifting the hand carries it away.
class Striker final : public Toucher {
public:
    static constexpr float kLooseRate = 3.0f;    // Hz the stick swings at about the fulcrum...
    static constexpr float kPressedRate = 25.0f; // ...and pressed all the way (Press 1)
    static constexpr float kFall = 20.0f;        // m/s^2 its weight (and the hand's) pulls the tip into the head
    static constexpr float kPush = 150.0f;       // more, pressed all the way
    static constexpr float kLoosest = 1.0f;      // 1/s the grip damps the swing: grip 0...
    static constexpr float kTightest = 1000.0f;  // ...and grip 1
    static constexpr float kHopRate = 100.0f;    // catches a second, lying on the head, dragged fast
    static constexpr float kHopSpeed = 0.6f;     // m/s a catch throws a loose stick up, dragged fast
    static constexpr float kLiftSpeed = 0.5f;    // m/s the hand carries it away when lifted
    static constexpr float kStillSpeed = 0.02f;  // m/s: lying on the head, it moves no faster

    using Toucher::Toucher;
    void silence() noexcept override;
    void adopt(const Node& old) noexcept override;
    bool touching() const noexcept override { return touching_; }
    bool sounding() const noexcept override;
    float push(int frame, float free, float compliance) noexcept override;
    // Off the head, its place can move freely: nothing is pushed there until it lands again.
    bool followsPosition() const noexcept override { return touching_ && !onHead_; }
    bool takeStrikeStart() noexcept override { return std::exchange(started_, false); }

protected:
    void settingsChanged(const Context& c) noexcept override;
    float edge() const noexcept; // -0.5 at the centre .. 0.5 at the edge, times the Edge setting
    void trigger(float velocity, const Context& c) noexcept override;
    void process(const Context& c) noexcept override;

private:
    void prepareContact(float speed) noexcept; // stiffness and loss for a strike at `speed`
    float random() noexcept;                   // 0..1

    bool touching_ = false;
    bool started_ = false; // the body hasn't seen this strike yet
    bool first_ = false;   // no push calculated yet
    bool held_ = false;    // the hand is down near the head
    bool onHead_ = false;  // touching the head in the last sample
    bool lifting_ = false; // the hand has lifted and is carrying it away
    float place_ = 0.0f;   // of the striker, positive = into the body
    float speed_ = 0.0f;
    float lastFree_ = 0.0f;
    float stiffness_ = 0.0f;
    float loss_ = 0.0f;
    float inverseMass_ = 0.0f;
    float dt_ = 1.0f / 48000.0f;
    int samples_ = 0; // since the strike
    // The hand (see the class comment), per second: the swing's pull and damping, and the steady
    // pull into the head.
    float spring_ = 0.0f; // 1/s^2
    float damping_ = 0.0f; // 1/s
    float fall_ = 0.0f;   // m/s^2
    float hop_ = 0.0f;    // chance of a catch per sample, lying on the head
    float hopSpeed_ = 0.0f;
    int onSamples_ = 0;   // on the head in this block, for Lift
    int pushSamples_ = 0; // samples pushed in this block
    float highest_ = 0.0f; // m above the head, the most in this block
    std::uint32_t random_ = 0x2545F491u;
};

class MutingHand final : public Toucher {
public:
    using Toucher::Toucher;
    bool pushes() const noexcept override { return false; }
    float dampingAmount() const noexcept override;

protected:
    void settingsChanged(const Context& c) noexcept override;
    void process(const Context&) noexcept override {}
};

class ForceInput final : public Toucher {
public:
    using Toucher::Toucher;
    bool touching() const noexcept override { return force_ != nullptr; }
    float push(int frame, float, float) noexcept override { return force_[frame] * strength_; }

protected:
    void settingsChanged(const Context& c) noexcept override;
    void process(const Context& c) noexcept override { force_ = c.force; }

private:
    const float* force_ = nullptr;
    float strength_ = 1.0f;
};

// The bottom cymbal of a hi-hat, or anything else a body rests on or clashes with. Open sets how
// far below the touched spot it is (the gap; below 0 it presses into the body), and it travels
// there at most at Speed. Where the body moves into it, it pushes back like a stiff spring, so:
//   closing fast   the two clap together: the "chick"
//   nearly closed  a body ringing wider than the gap beats against it and sizzles
//   pressed        it holds the body and chokes it (Damping), harder the further it presses
// Pressed, it lets go gently, as a foot does: that makes no sound of its own.
// Tilt brings the body's rim down towards it, on top of the gap: a rocking top cymbal clashes on it.
// Cup: as the gap closes, the air between them cups the body's sound (see ModalBody::cupSound); how
// much, the body asks it (cupping()), growing as 1 / (1 + (gap / kCupGap)^3): squeezing air out of
// a gap is that much harder the narrower it is.
// Its Clash output is how suddenly the force changes (a steady press, or one changing evenly, is
// silent); its Gap output the gap (without the tilt), 0..1 for 0..param::stop::kGapOutMm. For
// drawing: control[0] is the gap right now in mm, control[1] how firmly it presses, 0..1.
class Stop final : public Toucher {
public:
    static constexpr float kTouches = 0.6f;     // Open at which it just touches
    static constexpr float kDeepest = 0.2e-3f;  // m it presses in at Open 0
    static constexpr float kReach = 3e-3f;      // m: further apart, the body never reaches it
    static constexpr float kCupGap = 0.7e-3f;   // m: at this gap, half the Cup
    static constexpr float kCupSteps = 32.0f;   // the cupping changes in steps, as the damping does

    using Toucher::Toucher;
    void silence() noexcept override;
    void adopt(const Node& old) noexcept override;
    bool sounding() const noexcept override { return gap_ != target_; }
    bool touching() const noexcept override { return std::min(gap_ - drop_, start_ - dropStart_) < kReach; }
    float push(int frame, float free, float compliance) noexcept override;
    float dampingAmount() const noexcept override { return damping_; }
    float cupping() const noexcept override { return cup_; }
    bool pressing() const noexcept override { return gap_ < 0.0f && gap_ > -0.5f; }

protected:
    void settingsChanged(const Context& c) noexcept override;
    void process(const Context& c) noexcept override;

private:
    float target_ = 0.0f;  // m, where Open puts it
    float gap_ = -1.0f;    // m, at the end of the block; < -0.5 = not placed yet
    float start_ = 0.0f;   // at its start
    float step_ = 0.0f;    // m per sample within the block
    float maxStep_ = 0.0f; // m per sample at Speed
    float stiffness_ = 0.0f;
    float damping_ = 0.0f;
    float cup_ = 0.0f;
    float drop_ = 0.0f;      // m the body's rim dips towards it (Tilt), at the end of the block
    float dropStart_ = 0.0f; // at its start
    float dropStep_ = 0.0f;  // m per sample within the block
    float lastFree_ = 0.0f;
    std::array<float, 2> steady_{}; // N: the force smoothed, and its change smoothed
    float smooth_ = 0.0f;  // per sample, for that
    bool fresh_ = true; // no push since it last came into reach
    float dt_ = 1.0f / 48000.0f;
    std::array<float, kBlock> clash_{}; // N, while the body runs: becomes sound[0] in the next block
};

// Something dragged over the body's surface: a finger, a stick, a brush. The surface is rough, so
// it is knocked by one grain after another, more of them the faster it goes, and each knock pushes
// the body where it touches. Slow, the knocks are separate ticks; fast, they blend into a hiss. As
// it moves, it pushes other modes: those that move where it is.
// Ridges spaces the grains evenly, as the grooves on a cymbal: then the knocks make a pitch that
// rises with the speed.
// The knocks don't depend on how the surface moves, so they are worked out before the body runs.
//
// Stickiness: stick-slip. The tip of the finger (or stick) is a small weight on a spring, as stiff as
// Hardness says (a soft thumb .. a stick), dragged along at kDragSpeed. While the friction holds,
// the tip stays on the surface and the spring stretches, pulling the surface along; once the pull
// is more than the friction can hold (kHold at Stickiness 1), the tip slips. Sliding, the friction is
// weaker the faster it goes (kSliding of what it holds, halfway there at kSlipSpeed), so the tip
// shoots forward until it comes to rest on the surface again, and sticks. Over and over: a
// stutter (a soft thumb dragged slowly: a tambourine's thumb roll), a squeak (faster, or harder),
// or, as the surface swings back and forth under it, a tone at the body's own pitch (a bow).
// (The stick-slip squeal of a rigid bow hair locking onto a string is the limit of a very stiff tip.)
class Scraper final : public Toucher {
public:
    static constexpr float kForce = 1.0f;      // N (rms) at Level 1, dragged as fast as it goes
    static constexpr float kHold = 3.0f;       // N the friction holds at most, Stickiness 1, the fastest drag
    static constexpr float kDragSpeed = 0.3f;  // m/s, the fastest drag
    static constexpr float kSliding = 0.4f;    // friction sliding fast / holding
    static constexpr float kSlipSpeed = 0.05f; // m/s
    static constexpr float kTipMass = 0.002f;  // kg
    static constexpr float kSoftTip = 300.0f;   // N/m at Hardness 0 (a thumb)...
    static constexpr float kHardTip = 30000.0f; // ...and at 1 (a stick)
    static constexpr float kStill = 1e-4f;     // Drag below this: not moving
    static constexpr double kDragSeconds = 0.008; // a change of Drag is followed this smoothly
    static constexpr double kLiftSeconds = 0.0003; // and of Lift (a bouncing stick), this quickly
    static constexpr float kOff = 0.01f;          // touching less than this: off the surface

    using Toucher::Toucher;
    void silence() noexcept override;
    void adopt(const Node& old) noexcept override;
    bool sounding() const noexcept override { return drag_ > kStill || setting(param::scraper::Drag) > kStill; }
    bool holds() const noexcept override { return setting(param::scraper::Stickiness) > 0.0f; }
    bool touching() const noexcept override { return touching_; }
    float push(int frame, float free, float compliance) noexcept override;

protected:
    void settingsChanged(const Context& c) noexcept override;
    void process(const Context& c) noexcept override;

private:
    float nextSpacing() noexcept; // until the next grain, in average spacings
    float random() noexcept;      // -1..1
    float friction(float drag, float on, float free, float compliance) noexcept; // on: 1 - Lift

    std::array<float, kBlock> force_{}; // N, this block's knocks
    std::array<float, kBlock> drags_{}; // Drag, sample by sample
    std::array<float, kBlock> on_{};    // 1 - Lift, sample by sample: how much it touches
    std::array<float, kBlock> slip_{};  // N, the friction while the body runs: Slip in the next block
    float lastFree_ = 0.0f;
    bool fresh_ = true;    // no friction since it last stopped
    float tipSpring_ = kSoftTip; // N/m
    float stretch_ = 0.0f; // m the spring is stretched: + pulls the tip and the surface forward
    float tipSpeed_ = 0.0f; // m/s, while it slides
    bool stuck_ = true;
    bool touching_ = false;
    float drag_ = 0.0f;     // Drag, followed smoothly
    float follow_ = 0.0f;   // share of the way per sample
    float touch_ = 1.0f;    // 1 - Lift, followed quickly
    float touchFollow_ = 1.0f;
    float phase_ = 0.0f;    // of the way to the next grain
    float spacing_ = 1.0f;  // that way, in average spacings
    float sharp_ = 1.0f;    // the knocks' low-pass, per sample (from Hardness)
    float makeUp_ = 1.0f;   // a duller knock is heard quieter: part of that is made up
    float low1_ = 0.0f, low2_ = 0.0f;  // the low-pass, two poles
    float dcIn_ = 0.0f, dcOut_ = 0.0f, dcKeep_ = 1.0f; // and a high-pass: the knocks all push one way
    float dt_ = 1.0f / 48000.0f;
    std::uint32_t random_ = 0x7F4A7C15u;
};

// A tambourine's jingles: pairs of thin metal discs threaded on pins, in slots round the frame. The
// hand holds the frame, which follows it a little softly (a wrist is not rigid); a hit on the pad
// throws it. Along the pins the discs are free: they keep moving while the frame speeds up or slows
// down, unless that is gentle enough for them to grip their pins, so they slide, clash together
// and hit the ends of their slot. Every clash rings both discs (two tones each, a little different
// for every disc) and adds a short scrape of noise; a disc lying against something rings shorter.
// Sound linked into it is a force in newtons on the frame: a Scraper's Slip shakes it.
class Jingles final : public Node {
public:
    static constexpr int kModes = 2; // per disc
    static constexpr float kKick = 0.25f; // ring per m/s of clash

    explicit Jingles(const PatchNode& node);
    void silence() noexcept override;
    void adopt(const Node& old) noexcept override;
    bool sounding() const noexcept override;
    void fillView(JinglesView& view) noexcept; // and starts collecting the next view's clashes

protected:
    void settingsChanged(const Context& c) noexcept override;
    void trigger(float velocity, const Context& c) noexcept override;
    void process(const Context& c) noexcept override;

private:
    using Discs = std::array<float, kMaxJingles>;
    using Modes = std::array<float, kMaxJingles * kModes>;

    void ring(int disc, float speed, float direction) noexcept;
    void updateTuning() noexcept;

    int discs_ = 0; // in use
    int slots_ = 0;
    int rows_ = 1;
    float gap_ = 0.006f;   // m
    float target_ = 0.0f;  // m: the hand, at the end of this block
    float hand_ = 0.0f;    // at its start
    bool placed_ = false;  // the frame has been put in the hand
    float frame_ = 0.0f;   // m
    float speed_ = 0.0f;   // m/s of the frame
    float acceleration_ = 0.0f; // the strongest since the last view
    float dt_ = 1.0f / 48000.0f;
    double rate_ = 48000.0;
    // Per disc: where it is in its slot (m from its lower end), its speed along the pin, what it
    // is made like, the hardest clash since the last view, and how much its ring dies each sample
    // while it lies against something.
    Discs x_{}, v_{}, tone_{}, second_{}, length_{}, loud_{}, hit_{};
    float bounce_ = 1.0f;  // how much of a clash's bounce the fingers leave
    float viscous_ = 0.0f; // 1/s
    float kickScale_ = 1.0f;
    float lying_ = 1.0f;    // ring kept per sample while lying against something
    float choked_ = 1.0f;   // by the fingers, per sample
    // The discs' tones, as for a Tube: each turns around a circle that shrinks.
    Modes re_{}, im_{}, turnRe_{}, turnIm_{};
    float tunedTone_ = -1.0f, tunedRing_ = -1.0f;
    double tunedRate_ = 0.0;
    // The scrape: band-passed noise, as loud as the clashes lately.
    float scrape_ = 0.0f, scrapeDecay_ = 0.0f;
    float bandG_ = 0.0f, bandK_ = 1.0f, bandA1_ = 0.0f, bandA2_ = 0.0f, bandA3_ = 0.0f, s1_ = 0.0f, s2_ = 0.0f;
    std::uint32_t random_ = 0x51ED270Bu;
};

class OutputNode final : public Node {
public:
    using Node::Node;
    // Adds the instrument's sound to out, with `gain` per channel ramping from one block to the next.
    void mix(const Context& c, float* outL, float* outR, float fadeGain, float fadeStep) noexcept;
    float peak() const noexcept { return peak_; }
    void silence() noexcept override { primed_ = false; }
    void adopt(const Node& old) noexcept override;

protected:
    void process(const Context&) noexcept override {}

private:
    float gainL_ = 0.0f;
    float gainR_ = 0.0f;
    float peak_ = 0.0f;
    bool primed_ = false; // the gains have been set once
};

std::unique_ptr<Node> makeNode(const PatchNode& node);

} // namespace totem::synth
