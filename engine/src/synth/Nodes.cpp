#include "Nodes.h"

#include <cmath>

namespace totem::synth {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kVelocityCurve = 1.4f; // soft playing stays soft
constexpr float kSixtyDb = 6.9077553f;

// --- Striker constants ---
constexpr float kExponent = 2.5f;          // push = stiffness * compression^2.5, as for felt and flesh
constexpr float kSoftContact = 0.012f;     // seconds a 1 m/s strike touches, hardness 0
constexpr float kHardContact = 0.0002f;    // hardness 1
constexpr double kLongestContact = 0.040;  // then the hand lets go
constexpr double kLetGo = 0.005;
constexpr float kLeft = 0.0005f;           // metres away: it won't come back

// --- Stop constants ---
constexpr float kSoftStop = 2e-3f;     // seconds a bounce off it lasts, Hardness 0
constexpr float kHardStop = 5e-5f;     // Hardness 1: metal on metal
constexpr float kStopLoss = 1.0f;      // s/m: how much of a clash is lost, more the faster it closes
constexpr float kPressSpeed = 0.01f;   // m/s: lets go this gently
constexpr float kCarry = 0.15e-3f;     // s: a Stop closing at 1 m/s presses on 0.15 mm past the foot
constexpr float kQuietClash = 1e-3f;   // N: a Stop's clash smaller than this is none (the hi-hat
                                       // hears it 0.0075 to one: -100 dB)
constexpr float kSteadySeconds = 0.001f; // force that changes slower than this doesn't clash
constexpr float kDampingSteps = 20.0f; // the damping changes in steps, as recalculating costs time

// --- Scraper constants ---
constexpr double kDcHz = 30.0; // the knocks' steady push is taken out below this

// Half of (contact time * speed / deepest compression) for that exponent: an integral with this
// closed form.
float contactIntegral() {
    static const float value = [] {
        const double a = 1.0 / (kExponent + 1.0);
        return static_cast<float>(a * std::tgamma(a) * std::sqrt(kPi) / std::tgamma(a + 0.5));
    }();
    return value;
}

float randomValue(std::uint32_t& state) noexcept { // -1..1
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(static_cast<std::int32_t>(state)) * (1.0f / 2147483648.0f);
}

// Rises in a straight line, then decays by 60 dB in the decay time.
struct AttackDecay {
    float level = 0.0f;
    float target = 0.0f; // > 0 while rising

    void start(float peak) noexcept { target = std::max(peak, level); }
    float next(float attackStep, float decayFactor) noexcept {
        if (target > 0.0f) {
            level += attackStep * target;
            if (level >= target) {
                level = target;
                target = 0.0f;
            }
        } else {
            level *= decayFactor;
        }
        return level;
    }
};

// --- Player and control nodes ---

class PlayerNode final : public Node { // Strike, Finger, Resting Hand, Pressure, Side, Scrape, Random
public:
    using Node::Node;
    void adopt(const Node& old) noexcept override {
        control = old.control;
        random_ = static_cast<const PlayerNode&>(old).random_;
    }

protected:
    void process(const Context& c) noexcept override {
        const PadControls& p = c.pad->controls;
        switch (type) {
        case NodeType::Strike:
            if (c.struck)
                control[1] = c.velocity;
            break;
        case NodeType::Finger: control = {p.position, p.size, p.fingerDown}; break;
        case NodeType::RestingHand: control = {p.handPosition, p.handAmount}; break;
        case NodeType::Pressure: control[0] = p.pressure; break;
        case NodeType::Side: control[0] = p.side; break;
        case NodeType::Scrape: control = {p.scrape, p.scrapePosition}; break;
        case NodeType::Random:
            if (c.struck)
                control[0] = randomValue(random_);
            break;
        default: break;
        }
    }

private:
    std::uint32_t random_ = 0x9E3779B9u;
};

// The foot on a hi-hat pedal (see param::pedal). It follows a finger lifting it at once (the Stop
// it is linked to moves no faster than its Speed anyway); let go, it falls, faster and faster, as
// far as all the way down in Drop, and the cymbals meet as fast as it is falling. It keeps where it
// is when the program goes quiet: an open hat that has stopped ringing is still open, and closes
// with a chick when let go.
// Its Down is the rod's place (linked to a Stop's Open, -1 from 1). The finger lifts the foot
// along a curve: from the bottom of the strip to where the cymbals part (Stop::kTouches) it presses
// them less and less, and above that most of the strip is near closed, where half open sizzles.
class PedalNode final : public Node {
public:
    using Node::Node;
    void adopt(const Node& old) noexcept override {
        const auto& o = static_cast<const PedalNode&>(old);
        control = o.control;
        down_ = o.down_;
        falling_ = o.falling_;
    }
    void silence() noexcept override { falling_ = 0.0f; }
    bool sounding() const noexcept override { return down_ < 1.0f && lift_ <= 0.0f; }

protected:
    void process(const Context& c) noexcept override {
        lift_ = c.pad->controls.pedalLift;
        const float target = 1.0f - footFor(std::clamp(lift_, 0.0f, 1.0f));
        if (down_ < 0.0f || lift_ > 0.0f) { // the first block, or the finger holds it
            down_ = target;
            falling_ = 0.0f;
        } else {
            const auto dt = static_cast<float>(c.frames / c.sampleRate);
            const float drop = setting(param::pedal::Drop);
            falling_ += 2.0f / (drop * drop) * dt; // all the way down, from rest, in Drop
            down_ = std::min(1.0f, down_ + falling_ * dt);
            if (down_ >= 1.0f)
                falling_ = 0.0f;
        }
        control[0] = down_;
    }

private:
    static constexpr float kNearClosed = 5.0f; // how steep the curve above the parting point

    static float footFor(float lift) noexcept { // 0..1, as Open
        if (lift <= Stop::kTouches)
            return lift;
        const float apart = (lift - Stop::kTouches) / (1.0f - Stop::kTouches);
        return Stop::kTouches + (1.0f - Stop::kTouches) * std::pow(apart, kNearClosed);
    }

    float lift_ = 0.0f;
    float down_ = -1.0f;   // < 0: not placed yet
    float falling_ = 0.0f; // per second
};

class LfoNode final : public Node {
public:
    using Node::Node;
    void adopt(const Node& old) noexcept override { phase_ = static_cast<const LfoNode&>(old).phase_; }

protected:
    void process(const Context& c) noexcept override {
        phase_ += setting(param::lfo::Rate) * c.frames / c.sampleRate;
        phase_ -= std::floor(phase_);
        control[0] = static_cast<float>(std::sin(2.0 * kPi * phase_));
    }

private:
    double phase_ = 0.0;
};

class EnvelopeNode final : public Node {
public:
    using Node::Node;
    void silence() noexcept override { env_ = {}; }
    void adopt(const Node& old) noexcept override { env_ = static_cast<const EnvelopeNode&>(old).env_; }

protected:
    void trigger(float velocity, const Context&) noexcept override { env_.start(velocity); }
    void process(const Context& c) noexcept override {
        const auto ms = static_cast<float>(1000.0 * c.frames / c.sampleRate);
        control[0] = env_.next(ms / setting(param::envelope::Attack),
                               std::exp(-kSixtyDb * ms / setting(param::envelope::Decay)));
    }

private:
    AttackDecay env_;
};

// --- Sound nodes ---

class TubeNode final : public Node {
public:
    using Node::Node;
    void silence() noexcept override { re_ = im_ = {}; }
    void adopt(const Node& old) noexcept override {
        re_ = static_cast<const TubeNode&>(old).re_;
        im_ = static_cast<const TubeNode&>(old).im_;
    }
    bool sounding() const noexcept override {
        float energy = 0.0f;
        for (std::size_t k = 0; k < kModes; ++k)
            energy += re_[k] * re_[k] + im_[k] * im_[k];
        return energy > 1e-9f;
    }

protected:
    void settingsChanged(const Context&) noexcept override { stale_ = true; }
    void process(const Context& c) noexcept override {
        const float semitones = c.pad->semitones * setting(param::tube::FollowPitch);
        if (stale_ || semitones != semitones_) {
            semitones_ = semitones;
            stale_ = false;
            update(c);
        }
        for (std::size_t i = 0; i < static_cast<std::size_t>(c.frames); ++i) {
            float out = 0.0f;
            for (std::size_t k = 0; k < kModes; ++k) {
                const float re = turnRe_[k] * re_[k] - turnIm_[k] * im_[k] + push_[k] * in_[i];
                im_[k] = turnRe_[k] * im_[k] + turnIm_[k] * re_[k];
                re_[k] = re;
                out += level_[k] * re;
            }
            sound[0][i] = out;
        }
    }

private:
    static constexpr std::size_t kModes = 4;

    void update(const Context& c) noexcept {
        const auto rate = static_cast<float>(c.sampleRate);
        const float pitch = setting(param::tube::Pitch) * std::exp2(semitones_ / 12.0f);
        const float shape = setting(param::tube::Shape);
        const float overtones = setting(param::tube::Overtones);
        float level = 1.0f;
        for (std::size_t k = 0; k < kModes; ++k) {
            const auto n = static_cast<float>(k);
            const float ratio = (1.0f - shape) * (2.0f * n + 1.0f) + shape * (n + 1.0f);
            const float omega = 2.0f * static_cast<float>(kPi) * pitch * ratio;
            const float loss = kSixtyDb / setting(param::tube::Decay) * ratio;
            const float angle = std::min(omega / rate, 2.8f);
            const float shrink = std::exp(-loss / rate);
            turnRe_[k] = shrink * std::cos(angle);
            turnIm_[k] = shrink * std::sin(angle);
            push_[k] = angle;
            level_[k] = level * std::clamp((0.45f - omega / (2.0f * static_cast<float>(kPi) * rate)) * 20.0f, 0.0f, 1.0f);
            level *= overtones;
        }
    }

    using Modes = std::array<float, kModes>;
    Modes re_{}, im_{}, turnRe_{}, turnIm_{}, push_{}, level_{};
    float semitones_ = 0.0f;
    bool stale_ = true;
};

class NoiseNode final : public Node {
public:
    using Node::Node;
    void silence() noexcept override {
        env_ = {};
        filter_.reset();
    }
    void adopt(const Node& old) noexcept override {
        const auto& o = static_cast<const NoiseNode&>(old);
        env_ = o.env_;
        filter_ = o.filter_;
        random_ = o.random_;
    }
    bool sounding() const noexcept override { return env_.target > 0.0f || env_.level > 1e-5f; }

protected:
    void settingsChanged(const Context& c) noexcept override {
        const float focus = setting(param::noise::Focus);
        filter_.set(setting(param::noise::Tone), 0.7f + 12.0f * focus * focus, c.sampleRate);
        const auto perMs = static_cast<float>(1000.0 / c.sampleRate);
        attackStep_ = std::min(1.0f, perMs / setting(param::noise::Attack));
        decayFactor_ = std::exp(-kSixtyDb * perMs / setting(param::noise::Decay));
    }
    void trigger(float velocity, const Context&) noexcept override { env_.start(std::pow(velocity, kVelocityCurve)); }
    void process(const Context& c) noexcept override {
        const float focus = setting(param::noise::Focus);
        for (std::size_t i = 0; i < static_cast<std::size_t>(c.frames); ++i) {
            const Svf::Out o = filter_.next(randomValue(random_));
            sound[0][i] = env_.next(attackStep_, decayFactor_) * (o.low + focus * (o.band - o.low));
        }
    }

private:
    AttackDecay env_;
    Svf filter_;
    float attackStep_ = 1.0f;
    float decayFactor_ = 0.0f;
    std::uint32_t random_ = 0x2545F491u;
};

// Snare wires and jingles: they rattle while what they sit on moves enough to throw them about,
// as loud as it moves beyond that. Follows the sound linked into it.
class RattleNode final : public Node {
public:
    using Node::Node;
    void silence() noexcept override {
        follow_ = 0.0f;
        filter_.reset();
    }
    void adopt(const Node& old) noexcept override {
        const auto& o = static_cast<const RattleNode&>(old);
        follow_ = o.follow_;
        filter_ = o.filter_;
        random_ = o.random_;
    }
    bool sounding() const noexcept override { return follow_ > 1e-5f; }

protected:
    void settingsChanged(const Context& c) noexcept override {
        const float focus = setting(param::rattle::Focus);
        filter_.set(setting(param::rattle::Tone), 0.7f + 12.0f * focus * focus, c.sampleRate);
        attack_ = static_cast<float>(std::exp(-1.0 / (kAttackSeconds * c.sampleRate)));
        release_ = static_cast<float>(std::exp(-1000.0 / (setting(param::rattle::Release) * c.sampleRate)));
    }
    void process(const Context& c) noexcept override {
        const float focus = setting(param::rattle::Focus);
        const float gap = setting(param::rattle::Gap);
        for (std::size_t i = 0; i < static_cast<std::size_t>(c.frames); ++i) {
            const float x = std::abs(in_[i]);
            follow_ = x > follow_ ? x + attack_ * (follow_ - x) : follow_ * release_;
            const Svf::Out o = filter_.next(randomValue(random_));
            sound[0][i] = std::max(0.0f, follow_ - gap) * (o.low + focus * (o.band - o.low));
        }
    }

private:
    static constexpr double kAttackSeconds = 0.0005;
    float follow_ = 0.0f;
    float attack_ = 0.0f;
    float release_ = 0.0f;
    Svf filter_;
    std::uint32_t random_ = 0x6C8E9CF5u;
};

class FilterNode final : public Node {
public:
    using Node::Node;
    void silence() noexcept override { filter_.reset(); }
    void adopt(const Node& old) noexcept override { filter_ = static_cast<const FilterNode&>(old).filter_; }

protected:
    void settingsChanged(const Context& c) noexcept override {
        const float r = setting(param::filter::Resonance);
        filter_.set(setting(param::filter::Cutoff), 0.6f + 20.0f * r * r, c.sampleRate);
    }
    void process(const Context& c) noexcept override {
        const float shape = 2.0f * setting(param::filter::Shape); // 0 low, 1 band, 2 high
        const float low = std::max(0.0f, 1.0f - shape);
        const float high = std::max(0.0f, shape - 1.0f);
        for (std::size_t i = 0; i < static_cast<std::size_t>(c.frames); ++i) {
            const Svf::Out o = filter_.next(in_[i]);
            sound[0][i] = low * o.low + (1.0f - low - high) * o.band + high * o.high;
        }
    }

private:
    Svf filter_;
};

class DriveNode final : public Node {
public:
    using Node::Node;

protected:
    void settingsChanged(const Context&) noexcept override {
        gain_ = std::pow(10.0f, setting(param::drive::Amount) / 20.0f);
        makeup_ = 1.0f / std::sqrt(gain_);
    }
    void process(const Context& c) noexcept override {
        for (std::size_t i = 0; i < static_cast<std::size_t>(c.frames); ++i)
            sound[0][i] = std::tanh(in_[i] * gain_) * makeup_;
    }

private:
    float gain_ = 1.0f;
    float makeup_ = 1.0f;
};

// A cymbal rocking on its stand (see param::swing). It rocks two ways at once, along the stand's
// soft and stiff directions, which lie kAxisAngle either side of the listener's. A hit pushes it
// towards the listener, so it rocks both ways, a little out of step: the lean towards the listener
// grows and shrinks slowly as it wobbles.
// The sound passes through: split into lows and highs, the highs swell with the lean (a plate much
// wider than their wavelength beams them out of its face), the lows a little.
// With Clash on, its rim can't dip below Gap: it bounces off what is there, keeping kBounce of its
// speed. The Drop output is how far the rim dips (and, as it bounces, how far it would have gone
// on in the next block: the hit that the Stop it is linked to feels); 0 with Clash off. With
// nothing below (Gap 0) it is held flat.
class SwingNode final : public Node {
public:
    using Node::Node;
    void silence() noexcept override {
        tilt_ = {};
        speed_ = {};
        low_ = 0.0f;
        gainLow_ = gainHigh_ = 1.0f;
        control = {};
    }
    void adopt(const Node& old) noexcept override {
        const auto& o = static_cast<const SwingNode&>(old);
        tilt_ = o.tilt_;
        speed_ = o.speed_;
        low_ = o.low_;
        gainLow_ = o.gainLow_;
        gainHigh_ = o.gainHigh_;
        control = o.control;
    }
    bool sounding() const noexcept override {
        return std::abs(tilt_[0]) + std::abs(tilt_[1]) > kStill || std::abs(speed_[0]) + std::abs(speed_[1]) > kStill;
    }

protected:
    void settingsChanged(const Context& c) noexcept override {
        split_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * kSplitHz / c.sampleRate));
    }
    void trigger(float velocity, const Context&) noexcept override {
        // The nearer the edge it lands, the more it turns the cymbal; a hand holding it stops that.
        const float kick = setting(param::swing::Kick) * kRadian * velocity * setting(param::swing::Position) *
                           (1.0f - setting(param::swing::Hold));
        for (std::size_t a = 0; a < 2; ++a) // as fast as rocks it that far
            speed_[a] += omega(a) * kick * kListener[a];
    }
    void process(const Context& c) noexcept override {
        // Steps much shorter than a swing: the plain way is accurate enough.
        const auto dt = static_cast<float>(c.frames / c.sampleRate);
        const float damping = kSixtyDb / setting(param::swing::Decay) + setting(param::swing::Hold) * kHoldLoss;
        for (std::size_t a = 0; a < 2; ++a) {
            const float w = omega(a);
            speed_[a] += (-w * w * tilt_[a] - 2.0f * damping * speed_[a]) * dt;
            tilt_[a] += speed_[a] * dt;
        }
        const float radius = setting(param::swing::Radius) * 0.01f;
        const float room = setting(param::swing::Gap) * 0.001f; // m below the rim
        float onward = 0.0f; // m the rim would have gone on into what stopped it
        if (room <= 0.0f) { // together: held flat
            tilt_ = {};
            speed_ = {};
        } else if (setting(param::swing::Clash) > 0.5f) {
            const float most = room / radius;
            const float size = std::hypot(tilt_[0], tilt_[1]);
            if (size > most) {
                const std::array<float, 2> way{tilt_[0] / size, tilt_[1] / size};
                const float out = speed_[0] * way[0] + speed_[1] * way[1];
                if (out > 0.0f) { // bounces back
                    onward = out * radius * dt;
                    for (std::size_t a = 0; a < 2; ++a)
                        speed_[a] -= (1.0f + kBounce) * out * way[a];
                }
                for (std::size_t a = 0; a < 2; ++a)
                    tilt_[a] = way[a] * most;
            }
        }
        const float lean = tilt_[0] * kListener[0] + tilt_[1] * kListener[1];
        control[0] = control[1] = lean / (param::swing::kShownTilt * kRadian); // [1]: the Tilt output
        // Rocking freely, its rim passes what is below without touching it.
        const float drop = setting(param::swing::Clash) > 0.5f ? radius * std::hypot(tilt_[0], tilt_[1]) + onward : 0.0f;
        control[2] = std::clamp(drop * 1000.0f / param::stop::kGapOutMm, 0.0f, 1.0f); // the Drop output

        const float swell = setting(param::swing::Depth) * lean / kFullSwell;
        const float high = std::clamp(1.0f + swell, kQuietest, kLoudest);
        const float lowGain = 1.0f + kLowShare * (high - 1.0f);
        const float stepHigh = (high - gainHigh_) / static_cast<float>(c.frames);
        const float stepLow = (lowGain - gainLow_) / static_cast<float>(c.frames);
        for (std::size_t i = 0; i < static_cast<std::size_t>(c.frames); ++i) {
            gainHigh_ += stepHigh;
            gainLow_ += stepLow;
            low_ += split_ * (in_[i] - low_);
            sound[0][i] = gainLow_ * low_ + gainHigh_ * (in_[i] - low_);
        }
        gainHigh_ = high;
        gainLow_ = lowGain;
    }

private:
    static constexpr float kRadian = static_cast<float>(kPi / 180.0);
    static constexpr float kStiffer = 1.15f;   // the stiff direction rocks this much faster
    static constexpr float kAxisAngle = 0.61f; // radians (35 degrees) between the soft one and the listener
    static constexpr float kHoldLoss = 25.0f;  // 1/s a firmly holding hand adds
    static constexpr float kFullSwell = 10.0f * kRadian; // leaning this far at Depth 1: the highs twice as loud
    static constexpr float kQuietest = 0.15f, kLoudest = 2.5f; // the highs' gain stays within these
    static constexpr float kLowShare = 0.3f;   // the lows swell this much of what the highs do
    static constexpr double kSplitHz = 1500.0;
    static constexpr float kStill = 2e-4f;     // radians (or per second): it has stopped
    static constexpr float kBounce = 0.6f;     // of its speed it keeps, bouncing off what is below
    static inline const std::array<float, 2> kListener{std::cos(kAxisAngle), std::sin(kAxisAngle)};

    float omega(std::size_t axis) const noexcept {
        return 2.0f * static_cast<float>(kPi) * setting(param::swing::Rate) * (axis == 0 ? 1.0f : kStiffer);
    }

    std::array<float, 2> tilt_{};  // radians, along the soft and the stiff direction
    std::array<float, 2> speed_{}; // radians per second
    float low_ = 0.0f;
    float split_ = 0.2f;
    float gainLow_ = 1.0f, gainHigh_ = 1.0f;
};

} // namespace

// --- Node ---------------------------------------------------------------------------------------

Node::Node(const PatchNode& node) : id(node.id), type(node.type), info_(nodeInfo(node.type)), base_(node.params) {
    normalised_.fill(-1.0f);
    // A striker asks its body for the centre before the body has run for the first time.
    for (std::size_t i = 0; i < info_.params.size(); ++i)
        value_[i] = info_.params[i].toValue(base_[i]);
}

void Node::run(const Context& c) noexcept {
    std::array<float, kMaxNodeParams> now = base_;
    if (c.pad->overrideParam >= 0 && c.pad->overrideNode == id && c.pad->overrideParam < kMaxNodeParams)
        now[static_cast<std::size_t>(c.pad->overrideParam)] = c.pad->overrideValue;
    for (const ControlLink& link : controlLinks)
        now[static_cast<std::size_t>(link.param)] += link.amount * *link.source;
    bool changed = preparedRate_ != c.sampleRate;
    for (std::size_t i = 0; i < info_.params.size(); ++i) {
        now[i] = std::clamp(now[i], 0.0f, 1.0f);
        if (now[i] == normalised_[i])
            continue;
        normalised_[i] = now[i];
        value_[i] = info_.params[i].toValue(now[i]);
        changed = true;
    }
    if (changed) {
        preparedRate_ = c.sampleRate;
        settingsChanged(c);
    }
    if (c.struck && triggerAmount > 0.0f) {
        strikeVelocity = std::min(1.0f, c.velocity * triggerAmount);
        ++strikes;
        trigger(strikeVelocity, c);
    }
    if (!soundLinks.empty()) {
        in_.fill(0.0f);
        for (const SoundLink& link : soundLinks)
            for (std::size_t i = 0; i < kBlock; ++i)
                in_[i] += link.amount * link.source[i];
    }
    process(c);
}

float Node::normalisedSetting(int p) const noexcept {
    const auto i = static_cast<std::size_t>(p);
    return normalised_[i] >= 0.0f ? normalised_[i] : base_[i]; // before the first block: as edited
}

// --- Striker ------------------------------------------------------------------------------------

void Striker::silence() noexcept {
    touching_ = started_ = first_ = onHead_ = lifting_ = false;
    speed_ = 0.0f;
    onSamples_ = pushSamples_ = 0;
}

void Striker::adopt(const Node& node) noexcept {
    const auto& o = static_cast<const Striker&>(node);
    control = o.control;
    touching_ = o.touching_;
    started_ = o.started_;
    first_ = o.first_;
    held_ = o.held_;
    onHead_ = o.onHead_;
    lifting_ = o.lifting_;
    place_ = o.place_;
    speed_ = o.speed_;
    lastFree_ = o.lastFree_;
    stiffness_ = o.stiffness_;
    loss_ = o.loss_;
    samples_ = o.samples_;
    random_ = o.random_;
}

float Striker::edge() const noexcept {
    const float place = body != nullptr ? std::min(1.0f, std::abs(body->placeOf(position_))) : 0.5f;
    return setting(param::striker::Edge) * (place - 0.5f);
}

float Striker::random() noexcept { return 0.5f + 0.5f * randomValue(random_); }

bool Striker::sounding() const noexcept {
    return touching_ && held_ && (!onHead_ || std::abs(speed_) > kStillSpeed); // still bouncing
}

void Striker::settingsChanged(const Context& c) noexcept {
    dt_ = static_cast<float>(1.0 / c.sampleRate);
    position_ = setting(param::striker::Position);
    width_ = std::max(0.0f, setting(param::striker::Width) * (1.0f - 2.0f * edge()));
    inverseMass_ = 1000.0f / setting(param::striker::Weight);
    const float press = setting(param::striker::Press);
    const float grip = setting(param::striker::Grip);
    const float rate = 2.0f * static_cast<float>(kPi) * kLooseRate * std::pow(kPressedRate / kLooseRate, press);
    spring_ = rate * rate;
    damping_ = kLoosest * std::pow(kTightest / kLoosest, grip);
    fall_ = kFall + press * kPush;
    const float drag = setting(param::striker::Drag);
    hop_ = kHopRate * drag * dt_;
    const float loose = 1.0f - grip;
    hopSpeed_ = kHopSpeed * drag * loose * loose * loose; // a firm grip holds it down
}

// The stiffness that makes a 1 m/s strike on a rigid surface touch it for as long as the hardness
// says, and the loss that takes the share Damping says out of a strike at `speed`.
void Striker::prepareContact(float speed) noexcept {
    const float hardness = std::clamp(setting(param::striker::Hardness) + edge(), 0.0f, 1.0f);
    const float seconds = kSoftContact * std::pow(kHardContact / kSoftContact, hardness);
    stiffness_ = 0.5f * (kExponent + 1.0f) / inverseMass_ * std::pow(2.0f * contactIntegral() / seconds, kExponent + 1.0f);
    loss_ = 1.5f * setting(param::striker::Damping) / speed;
}

void Striker::trigger(float velocity, const Context&) noexcept {
    const float speed = setting(param::striker::Speed) * std::pow(velocity, kVelocityCurve);
    if (speed <= 1e-4f || body == nullptr)
        return;
    speed_ = speed;
    prepareContact(speed_);
    samples_ = 0;
    lifting_ = false;
    touching_ = started_ = first_ = true;
}

void Striker::process(const Context& c) noexcept {
    // Lift, for the block just gone: how much of it the stick spent off the head.
    control[1] = !touching_          ? 1.0f
                 : pushSamples_ > 0 ? 1.0f - static_cast<float>(onSamples_) / static_cast<float>(pushSamples_)
                 : onHead_          ? 0.0f
                                    : 1.0f;
    onSamples_ = pushSamples_ = 0;
    control[2] = touching_ ? highest_ : 0.0f; // Height, for drawing
    highest_ = 0.0f;

    const bool held = setting(param::striker::Hand) >= 0.5f;
    if (held_ && !held && touching_) {
        // The hand lifts and carries the stick away; the push ends within kLetGo (sooner, if the
        // strike's own time is nearly up).
        lifting_ = true;
        const int longest = static_cast<int>(kLongestContact * c.sampleRate);
        samples_ = std::max(samples_, longest - static_cast<int>(kLetGo * c.sampleRate));
    }
    held_ = held;
    if (held_ && !touching_ && body != nullptr) {
        // The hand comes down without a strike: the stick is laid on the head.
        prepareContact(1.0f);
        speed_ = 0.0f;
        samples_ = 0;
        lifting_ = onHead_ = false;
        touching_ = first_ = true;
    }
}

float Striker::push(int /*frame*/, float free, float compliance) noexcept {
    if (first_) { // it arrives exactly now, wherever the surface is
        first_ = false;
        place_ = free;
        lastFree_ = free;
    }
    const float depth = place_ - free;
    const float closing = speed_ - (free - lastFree_) / dt_;
    lastFree_ = free;

    float force = 0.0f;
    if (depth > 0.0f) {
        const float elastic = stiffness_ * depth * depth * std::sqrt(depth);
        const float slope = kExponent * elastic / depth;
        // How far both sides move apart by the next sample per newton. Dividing by this keeps very
        // stiff contacts stable, where a plain calculation would explode.
        const float give = compliance + dt_ * dt_ * inverseMass_;
        force = elastic * std::max(0.0f, 1.0f + loss_ * closing) / (1.0f + (slope + elastic * loss_ / dt_) * give);
    }
    const float longest = static_cast<float>(kLongestContact) / dt_;
    const float left = longest - static_cast<float>(samples_);
    if (!held_) // a hand that isn't there lets go: a throw touches only so long
        force *= std::clamp(left * dt_ / static_cast<float>(kLetGo), 0.0f, 1.0f);

    speed_ -= force * inverseMass_ * dt_;
    if (held_) {
        // The hand: the stick's weight and the push into the head, the swing about the fulcrum
        // (the head's surface at rest is 0), and the grip holding the swing back.
        speed_ += (fall_ - spring_ * place_ - damping_ * speed_) * dt_;
        // Dragged, a loose stick lying on the head catches on it and hops.
        if (depth > 0.0f && hop_ > 0.0f && random() < hop_)
            speed_ = std::min(speed_, -hopSpeed_ * (0.5f + 0.5f * random()));
    } else if (lifting_ && speed_ > -kLiftSpeed) {
        speed_ += (-kLiftSpeed - speed_) * std::min(1.0f, dt_ / static_cast<float>(kLetGo));
    }
    place_ += speed_ * dt_;
    samples_ = std::min(samples_ + 1, 1 << 30);
    onHead_ = depth > 0.0f;
    highest_ = std::max(highest_, -depth);
    ++pushSamples_;
    if (onHead_)
        ++onSamples_;
    if (!held_ && (left <= 0.0f || (depth < -kLeft && speed_ < 0.0f)))
        touching_ = false;
    return force;
}

// --- Muting Hand, Force Input -------------------------------------------------------------------

float MutingHand::dampingAmount() const noexcept { return setting(param::hand::Amount); }

void MutingHand::settingsChanged(const Context&) noexcept {
    position_ = setting(param::hand::Position);
    width_ = setting(param::hand::Width);
}

void ForceInput::settingsChanged(const Context&) noexcept {
    position_ = setting(param::force::Position);
    width_ = setting(param::force::Width);
    strength_ = setting(param::force::Strength);
}

// --- Stop ---------------------------------------------------------------------------------------

void Stop::silence() noexcept {
    clash_.fill(0.0f);
    drop_ = dropStart_ = dropStep_ = 0.0f;
    step_ = 0.0f;
    // Pressed together (a closed hi-hat, the foot resting on the pedal), it stays pressed, and the
    // body keeps the shape it holds it in (see ModalBody::silence): it wakes as it went quiet.
    if (!pressing())
        steady_ = {};
}

void Stop::adopt(const Node& node) noexcept {
    const auto& o = static_cast<const Stop&>(node);
    gap_ = o.gap_;
    drop_ = o.drop_;
    lastFree_ = o.lastFree_;
    steady_ = o.steady_;
    fresh_ = o.fresh_;
    clash_ = o.clash_;
}

void Stop::settingsChanged(const Context& c) noexcept {
    dt_ = static_cast<float>(1.0 / c.sampleRate);
    position_ = setting(param::stop::Position);
    width_ = setting(param::stop::Width);
    maxStep_ = setting(param::stop::Speed) * dt_;
    smooth_ = 1.0f - std::exp(-dt_ / kSteadySeconds);
    const float open = setting(param::stop::Open);
    if (open >= kTouches) {
        // As the rod moves: a foot falling onto the pedal brings them together as fast as it falls.
        // (The Pedal gives a finger lifting it most of the strip near closed.)
        target_ = setting(param::stop::Gap) * 0.001f * (open - kTouches) / (1.0f - kTouches);
    } else {
        target_ = -kDeepest * (kTouches - open) / kTouches;
    }
    // A spring that a body of this mass bounces off in the contact time that Hardness gives.
    const float seconds = kSoftStop * std::pow(kHardStop / kSoftStop, setting(param::stop::Hardness));
    const float mass = body != nullptr ? body->mass() : 0.1f;
    stiffness_ = mass * static_cast<float>(kPi * kPi) / (seconds * seconds);
}

void Stop::process(const Context& c) noexcept {
    // Output 1: Clash. Held pressed together, what is left of the cymbal's ringing still stirs the
    // force a little for a long time: far too little to hear, but enough to keep a Rattle going.
    const bool heard = std::any_of(clash_.begin(), clash_.end(), [](float f) { return f > kQuietClash; });
    sound[1] = clash_;
    if (!heard)
        sound[1].fill(0.0f);
    clash_.fill(0.0f);
    if (gap_ < -0.5f) // the first block: it is already where it should be
        gap_ = target_;
    start_ = gap_;
    const auto frames = static_cast<float>(c.frames);
    // It closes at Speed, right into the press: that is the chick. Pressed, it lets go gently until
    // they part, as a foot does, then opens at Speed.
    const bool lettingGo = target_ > gap_ && gap_ < 0.0f;
    const float most = (lettingGo ? kPressSpeed * dt_ : maxStep_) * frames;
    float end = gap_ + std::clamp(target_ - gap_, -most, most);
    if (lettingGo)
        end = std::min(end, 0.0f);
    // Closing into the press, the cymbals don't stop dead where the foot puts them: carried by
    // their weight, they press on as far as the speed they came at takes them (kCarry), then the
    // foot's place takes over again (letting go gently). So a foot falling onto the pedal chicks.
    const float coming = -step_ * frames; // m it closed in the last block
    if (!lettingGo && coming > 0.0f && target_ <= 0.0f && end <= target_ + 1e-9f) { // (within rounding)
        const float deepest = std::max(-kDeepest, target_ - coming / (frames * dt_) * kCarry);
        end = std::max(std::min(end, deepest), gap_ - std::max(coming, most));
    }
    if (std::abs(target_ - end) < 1e-9f)
        end = target_;
    step_ = (end - gap_) / frames;
    gap_ = end;
    dropStart_ = drop_;
    drop_ = setting(param::stop::Tilt) * 0.001f;
    dropStep_ = (drop_ - dropStart_) / frames;
    if (!touching())
        fresh_ = true;
    // Pressed together, it holds the body: the further it presses, the firmer.
    const float pressed = std::clamp(-gap_ / kDeepest, 0.0f, 1.0f);
    const float amount = pressed > 0.0f ? setting(param::stop::Damping) * (0.35f + 0.65f * pressed) : 0.0f;
    damping_ = std::round(amount * kDampingSteps) / kDampingSteps;
    control[0] = gap_ * 1000.0f;
    control[1] = pressed;
    control[2] = std::clamp(gap_ * 1000.0f / param::stop::kGapOutMm, 0.0f, 1.0f); // the Gap output
    const float near = gap_ <= 0.0f ? 1.0f : 1.0f / (1.0f + std::pow(gap_ / kCupGap, 3.0f));
    // Rounded down: wide open, the little that is left would still shorten the ringing.
    cup_ = std::floor(setting(param::stop::Cup) * near * kCupSteps) / kCupSteps;
}

float Stop::push(int frame, float free, float compliance) noexcept {
    const float place = start_ + step_ * static_cast<float>(frame + 1) - (dropStart_ + dropStep_ * static_cast<float>(frame + 1));
    if (fresh_) {
        fresh_ = false;
        lastFree_ = free;
    }
    const float depth = free - place;
    const float closing = (free - lastFree_) / dt_ - (step_ - dropStep_) / dt_;
    lastFree_ = free;
    float force = 0.0f;
    if (depth > 0.0f) {
        // As for the Striker: dividing by how far both move by the next sample keeps a stiff spring
        // stable. And never more than puts the body back on its surface by the next sample: more would
        // throw it off harder than it came.
        const float elastic = stiffness_ * depth;
        const float loss = std::max(0.0f, 1.0f + kStopLoss * closing);
        force = elastic * loss / (1.0f + (stiffness_ * loss + elastic * kStopLoss / dt_) * compliance);
        if (compliance > 0.0f)
            force = std::min(force, (depth + std::max(0.0f, closing) * dt_) / compliance);
    }
    // Twice high-passed: a force rising evenly, as when pressing in, leaves nothing.
    steady_[0] += smooth_ * (force - steady_[0]);
    const float change = force - steady_[0];
    steady_[1] += smooth_ * (change - steady_[1]);
    clash_[static_cast<std::size_t>(frame)] += std::abs(change - steady_[1]);
    return -force; // pushes the body back the way it came
}

// --- Scraper ------------------------------------------------------------------------------------

void Scraper::silence() noexcept {
    touching_ = false;
    fresh_ = true;
    slip_.fill(0.0f);
    sound[1].fill(0.0f);
    drag_ = phase_ = 0.0f;
    low1_ = low2_ = dcIn_ = dcOut_ = 0.0f;
    force_.fill(0.0f);
}

void Scraper::adopt(const Node& node) noexcept {
    const auto& o = static_cast<const Scraper&>(node);
    touching_ = o.touching_;
    drag_ = o.drag_;
    phase_ = o.phase_;
    spacing_ = o.spacing_;
    low1_ = o.low1_;
    low2_ = o.low2_;
    dcIn_ = o.dcIn_;
    dcOut_ = o.dcOut_;
    random_ = o.random_;
    lastFree_ = o.lastFree_;
    fresh_ = o.fresh_;
    slip_ = o.slip_;
    stretch_ = o.stretch_;
    tipSpeed_ = o.tipSpeed_;
    stuck_ = o.stuck_;
}

void Scraper::settingsChanged(const Context& c) noexcept {
    dt_ = static_cast<float>(1.0 / c.sampleRate);
    position_ = setting(param::scraper::Position);
    width_ = setting(param::scraper::Width);
    follow_ = static_cast<float>(1.0 - std::exp(-1.0 / (kDragSeconds * c.sampleRate)));
    touchFollow_ = static_cast<float>(1.0 - std::exp(-1.0 / (kLiftSeconds * c.sampleRate)));
    // Hardness: the knocks are low-passed at 400 Hz (soft) .. 18 kHz (hard).
    const double nyquist = 0.5 * c.sampleRate;
    const double cutoff = std::min(400.0 * std::pow(45.0, setting(param::scraper::Hardness)), 0.9 * nyquist);
    sharp_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * cutoff / c.sampleRate));
    makeUp_ = static_cast<float>(std::pow(nyquist / cutoff, 0.25));
    tipSpring_ = kSoftTip * std::pow(kHardTip / kSoftTip, setting(param::scraper::Hardness));
    dcKeep_ = static_cast<float>(1.0 - 2.0 * kPi * kDcHz / c.sampleRate);
}

float Scraper::random() noexcept { return randomValue(random_); }

// Grit at random: the spacings vary as the waits between random events do (exponentially, mean 1).
// Ridges: all the same.
float Scraper::nextSpacing() noexcept {
    const float ridges = setting(param::scraper::Ridges);
    const float u = std::max(1e-4f, 0.5f + 0.5f * random());
    return std::clamp(ridges + (1.0f - ridges) * -std::log(u), 0.05f, 8.0f);
}

void Scraper::process(const Context& c) noexcept {
    sound[1] = slip_; // output 1: Slip
    slip_.fill(0.0f);
    const float level = setting(param::scraper::Level);
    const bool grips = setting(param::scraper::Stickiness) > 0.0f;
    const float touch = 1.0f - setting(param::scraper::Lift);
    const float target = level > 0.0f || grips ? setting(param::scraper::Drag) : 0.0f;
    const float grain = setting(param::scraper::Grain);
    const float ridges = setting(param::scraper::Ridges);
    // The force's mean square is grains per sample times the knocks' mean square. A knock is as
    // strong as keeps that at kForce * Level^2 * Drag (rms): slower, the knocks are fewer and a
    // little weaker each.
    const float loud = kForce * level * level * std::sqrt(3.0f) * makeUp_;
    bool moving = false;
    for (std::size_t i = 0; i < static_cast<std::size_t>(c.frames); ++i) {
        drag_ += follow_ * (target - drag_);
        drags_[i] = drag_;
        touch_ += touchFollow_ * (touch - touch_);
        on_[i] = touch_;
        float knock = 0.0f;
        if (drag_ > kStill) {
            moving = true;
            const float perSample = std::min(1.0f, grain * drag_ * dt_);
            phase_ += perSample / spacing_;
            for (int n = 0; phase_ >= 1.0f && n < 4; ++n) {
                phase_ -= 1.0f;
                spacing_ = nextSpacing();
                // Grit knocks this way and that; a ridge always the same way, a little unevenly.
                knock += (1.0f - ridges) * random() + ridges * (0.8f + 0.2f * random());
            }
            phase_ = std::min(phase_, 1.0f);
            knock *= loud * drag_ / std::sqrt(perSample);
        }
        low1_ += sharp_ * (knock - low1_);
        low2_ += sharp_ * (low1_ - low2_);
        const float out = low2_ - dcIn_ + dcKeep_ * dcOut_;
        dcIn_ = low2_;
        dcOut_ = out;
        force_[i] = out * touch_; // lifted off the surface, the grit doesn't reach it
        moving = moving || std::abs(out) > 1e-7f;
    }
    if (!moving) {
        low1_ = low2_ = dcIn_ = dcOut_ = 0.0f; // nothing left of the last knock
        drag_ = 0.0f;
        fresh_ = true;
    }
    touching_ = moving;
}

float Scraper::push(int frame, float free, float compliance) noexcept {
    const auto i = static_cast<std::size_t>(frame);
    float force = force_[i];
    if (setting(param::scraper::Stickiness) > 0.0f && drags_[i] > kStill) {
        const float f = friction(drags_[i], on_[i], free, compliance);
        slip_[i] = f;
        force += f;
    }
    return force;
}

// The friction this sample, pushing the surface: the spring's pull while the tip holds, the
// sliding friction while it slips.
float Scraper::friction(float drag, float on, float free, float /*compliance*/) noexcept {
    if (on < kOff) { // lifted off: it starts afresh when it touches again
        fresh_ = true;
        return 0.0f;
    }
    if (fresh_) {
        fresh_ = false;
        lastFree_ = free;
        stretch_ = tipSpeed_ = 0.0f;
        stuck_ = true;
    }
    const float surface = (free - lastFree_) / dt_; // how fast it moves without this push
    lastFree_ = free;
    // Pressing as firmly as it drags: what it holds fades in and out with the drag, so the surface
    // isn't let go of with a jolt when the finger stops.
    const float hold = kHold * setting(param::scraper::Stickiness) * std::sqrt(drag) * on;
    const float finger = kDragSpeed * drag;
    if (stuck_) {
        // The tip moves with the surface (`free` already has the earlier pushes in it); the finger
        // runs on, stretching the spring. A fingertip is soft enough next to the body that this
        // needs no solving together with it: a push of 1 N moves even a light skin far less in
        // one sample than it stretches the spring.
        stretch_ += (finger - surface) * dt_;
        const float pull = tipSpring_ * stretch_;
        if (std::abs(pull) <= hold)
            return pull;
        stuck_ = false; // too much: it slips
        tipSpeed_ = surface;
    }
    // Sliding at w over the surface: the friction holds it back and drags the surface along.
    const float w = tipSpeed_ - surface;
    const float direction = w != 0.0f ? std::copysign(1.0f, w) : std::copysign(1.0f, stretch_);
    const float rubbing = direction * hold * (kSliding + (1.0f - kSliding) / (1.0f + std::abs(w) / kSlipSpeed));
    tipSpeed_ += (tipSpring_ * stretch_ - rubbing) / kTipMass * dt_;
    stretch_ += (finger - tipSpeed_) * dt_;
    const float now = tipSpeed_ - surface;
    if (now * direction <= 0.0f && std::abs(tipSpring_ * stretch_) <= hold) { // it has come to rest on the surface
        stuck_ = true;
        tipSpeed_ = surface;
    }
    return rubbing;
}

// --- Output -------------------------------------------------------------------------------------

void OutputNode::adopt(const Node& node) noexcept {
    const auto& o = static_cast<const OutputNode&>(node);
    gainL_ = o.gainL_;
    gainR_ = o.gainR_;
    primed_ = o.primed_;
}

void OutputNode::mix(const Context& c, float* outL, float* outR, float fadeGain, float fadeStep) noexcept {
    const float level = c.pad->gain * std::pow(10.0f, setting(param::output::Level) / 20.0f);
    const float pan = c.pad->room ? 0.0f : std::clamp(c.pad->pan + setting(param::output::Pan), -1.0f, 1.0f);
    const float angle = (pan + 1.0f) * 0.25f * static_cast<float>(kPi); // equal power, as in Voice
    const float targetL = level * std::cos(angle);
    const float targetR = level * std::sin(angle);
    if (!primed_) {
        primed_ = true;
        gainL_ = targetL;
        gainR_ = targetR;
    }
    const float stepL = (targetL - gainL_) / static_cast<float>(c.frames);
    const float stepR = (targetR - gainR_) / static_cast<float>(c.frames);
    peak_ = 0.0f;
    for (int i = 0; i < c.frames; ++i) {
        gainL_ += stepL;
        gainR_ += stepR;
        fadeGain = std::max(0.0f, fadeGain - fadeStep);
        const float x = in_[static_cast<std::size_t>(i)] * fadeGain;
        outL[i] += x * gainL_;
        outR[i] += x * gainR_;
        peak_ = std::max(peak_, std::abs(x) * level);
    }
}

// --- Making nodes -------------------------------------------------------------------------------

std::unique_ptr<Node> makeNode(const PatchNode& n) {
    contactIntegral(); // worked out here, not on the audio thread
    switch (n.type) {
    case NodeType::Strike:
    case NodeType::Finger:
    case NodeType::RestingHand:
    case NodeType::Pressure:
    case NodeType::Side:
    case NodeType::Scrape:
    case NodeType::Random: return std::make_unique<PlayerNode>(n);
    case NodeType::Pedal: return std::make_unique<PedalNode>(n);
    case NodeType::Lfo: return std::make_unique<LfoNode>(n);
    case NodeType::Envelope: return std::make_unique<EnvelopeNode>(n);
    case NodeType::Striker: return std::make_unique<Striker>(n);
    case NodeType::MutingHand: return std::make_unique<MutingHand>(n);
    case NodeType::ForceInput: return std::make_unique<ForceInput>(n);
    case NodeType::Stop: return std::make_unique<Stop>(n);
    case NodeType::Scraper: return std::make_unique<Scraper>(n);
    case NodeType::Head: return std::make_unique<ModalBody>(n, headModes());
    case NodeType::Bar: return std::make_unique<ModalBody>(n, barModes());
    case NodeType::Cymbal: return std::make_unique<ModalBody>(n, cymbalModes());
    case NodeType::Tube: return std::make_unique<TubeNode>(n);
    case NodeType::Noise: return std::make_unique<NoiseNode>(n);
    case NodeType::Rattle: return std::make_unique<RattleNode>(n);
    case NodeType::Jingles: return std::make_unique<Jingles>(n);
    case NodeType::Swing: return std::make_unique<SwingNode>(n);
    case NodeType::Filter: return std::make_unique<FilterNode>(n);
    case NodeType::Drive: return std::make_unique<DriveNode>(n);
    case NodeType::Output: return std::make_unique<OutputNode>(n);
    case NodeType::Count: break;
    }
    return nullptr;
}

} // namespace totem::synth
