#pragma once

#include "ModeTable.h"
#include "totem/engine/synth/SynthProgram.h"

#include <algorithm>
#include <array>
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
        float position = -1.0f;
        float width = -1.0f;
        Modes step{};         // gain change per sample while moving to a new position
        int moveSamples = 0;  // left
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

    const ModeTable& table_;
    int modes_;
    bool tense_; // has Tension and Glide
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
};

class Striker final : public Toucher {
public:
    using Toucher::Toucher;
    void silence() noexcept override;
    void adopt(const Node& old) noexcept override;
    bool touching() const noexcept override { return touching_; }
    float push(int frame, float free, float compliance) noexcept override;
    bool followsPosition() const noexcept override { return false; }
    bool takeStrikeStart() noexcept override { return std::exchange(started_, false); }

protected:
    void settingsChanged(const Context& c) noexcept override;
    float edge() const noexcept; // -0.5 at the centre .. 0.5 at the edge, times the Edge setting
    void trigger(float velocity, const Context& c) noexcept override;
    void process(const Context&) noexcept override {}

private:
    bool touching_ = false;
    bool started_ = false; // the body hasn't seen this strike yet
    bool first_ = false;   // no push calculated yet
    float place_ = 0.0f;   // of the striker, positive = into the body
    float speed_ = 0.0f;
    float lastFree_ = 0.0f;
    float stiffness_ = 0.0f;
    float loss_ = 0.0f;
    float inverseMass_ = 0.0f;
    float dt_ = 1.0f / 48000.0f;
    int samples_ = 0; // since the strike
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
