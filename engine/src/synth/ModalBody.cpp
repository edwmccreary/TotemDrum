#include "Nodes.h"
#include "Simd.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace totem::synth {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kSixtyDb = 6.9077553f;     // ln(1000)
constexpr float kHandDamping = 80.0f;      // 1/s added by a firmly resting hand, per unit of mode shape squared
constexpr float kFullHitEnergy = 1.0f;     // (m/s)^2 at which Tension bends the pitch completely
constexpr float kSilentEnergy = 1e-9f;
constexpr float kRetuneStep = 0.01f;       // semitones
constexpr double kBendRiseSeconds = 0.002;

// Cymbal experiments (param::cymbal).
// Cascade: below kCascadeSplit times the pitch the modes give energy away, at most
// kMaxCascadeRate of it per second, half that when they hold kCascadeEnergy.
// The values were found by measuring the hi-hat's sound (tools/synth_lab sweep).
constexpr float kCascadeSplit = 8.0f;
constexpr float kMaxCascadeRate = 300.0f;  // 1/s, at Cascade 1: the rate goes as its square
constexpr float kCascadeEnergy = 0.005f;   // (m/s)^2, summed over the low modes: a gentle hit
constexpr double kRestHz = 20.0;           // how quickly the place a low mode is held at is followed
constexpr float kNoWashLimit = 999.0f;     // ms: Wash decay at its top leaves the high modes alone
constexpr float kLowModeSound = 0.1f;      // with Cascade: how loud the low modes are heard
constexpr float kWashLevel = 0.25f;        // with a Wash decay: the whole cymbal, so it is no louder
// Wander: at full Wander the high modes' pitches drift by kMaxWander of themselves (rms), about
// kWanderHz times a second, each following one of kWanderVoices noises.
constexpr float kMaxWander = 0.03f;
constexpr double kWanderHz = 50.0;
// Cup (param::stop::Cup), at full strength: the air film damps a mode by kFilmLoss / its ratio (the
// further the air flows, the wider its waves are, the harder it is to push out); the air between
// the cymbals rings at kAirRatio times the pitch (for 14" hats at 420 Hz: its first two modes, at
// 1.84 and 3.83 c / (2 pi radius)), with a Q of kAirQ, as loud as kAirRing of the underside's sound;
// the slit at the rim lets through the underside's sound up to kRimHz (kOpenRimHz: open); and the
// lows below kFullerRatio times the pitch come out kFuller louder.
constexpr float kFilmLoss = 40.0f; // 1/s
constexpr std::array<float, 2> kAirRatio{1.35f, 2.8f};
constexpr float kAirQ = 4.0f;
constexpr float kAirRing = 2.0f;
constexpr float kOpenRimHz = 16000.0f;
constexpr float kRimHz = 1500.0f;
constexpr float kFullerRatio = 2.0f;
constexpr float kFuller = 0.5f;

float randomSign(std::uint32_t& state) noexcept {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (state & 1u) != 0u ? 1.0f : -1.0f;
}

float randomValue(std::uint32_t& state) noexcept { // -1..1
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(static_cast<std::int32_t>(state)) * (1.0f / 2147483648.0f);
}

constexpr std::size_t at(int i) { return static_cast<std::size_t>(i); }
} // namespace

ModalBody::ModalBody(const PatchNode& node, const ModeTable& table)
    : Node(node), table_(table), modes_(table.count), tense_(node.type == NodeType::Head),
      cymbal_(node.type == NodeType::Cymbal) {
    washBoost_.fill(1.0f);
    if (!cymbal_)
        return;
    // Which way each mode drifts with its noise: made up, but the same every time, so neighbours
    // sharing a noise don't all move together.
    std::uint32_t state = 0x1234567u;
    for (int k = 0; k < modes_; ++k)
        wanderSign_[at(k)] = randomSign(state);
}

void ModalBody::addToucher(Toucher* t) {
    t->body = this;
    contacts_.emplace_back().toucher = t;
    pressed_ = pressed_ || t->type == NodeType::Stop || t->type == NodeType::ForceInput;
}

void ModalBody::silence() noexcept {
    bend_ = 0.0f;
    wander_.fill(0.0f);
    cupped_ = {};
    // Pressed (a closed hi-hat, the foot resting on the pedal), it is still held bent: it stops
    // ringing, and keeps that shape, so the press doesn't hit it when it wakes.
    const bool pressed = std::any_of(contacts_.begin(), contacts_.end(), [](const Contact& c) { return c.toucher->pressing(); });
    if (pressed) {
        re_ = heldRe_;
        im_ = heldIm_;
        return; // where it rests and its sound's steady offset stay as they are
    }
    re_.fill(0.0f);
    im_.fill(0.0f);
    restRe_.fill(0.0f);
    restIm_.fill(0.0f);
    heldRe_.fill(0.0f);
    heldIm_.fill(0.0f);
    steadyIn_ = steadyOut_ = {};
    for (Contact& c : contacts_) {
        c.followSamples = c.moveSamples = 0;
        c.shadowRe.fill(0.0f);
        c.shadowIm.fill(0.0f);
    }
}

void ModalBody::adopt(const Node& node) noexcept {
    const auto& old = static_cast<const ModalBody&>(node);
    re_ = old.re_;
    im_ = old.im_;
    bend_ = old.bend_;
    wander_ = old.wander_;
    restRe_ = old.restRe_;
    restIm_ = old.restIm_;
    heldRe_ = old.heldRe_;
    heldIm_ = old.heldIm_;
    steadyIn_ = old.steadyIn_;
    steadyOut_ = old.steadyOut_;
    cupMix_ = old.cupMix_;
    cupped_ = old.cupped_;
    for (Contact& c : contacts_)
        for (const Contact& o : old.contacts_)
            if (o.toucher->id == c.toucher->id && o.toucher->type == c.toucher->type) {
                Toucher* own = c.toucher;
                c = o;
                c.toucher = own;
            }
}

// Only ringing counts: a body that can be pressed (a hi-hat's cymbal, closed with the foot resting
// on the pedal) is held bent, and still, so the pad can go quiet. It is measured from where it is
// held (see followHeld).
bool ModalBody::sounding() const noexcept {
    float energy = 0.0f;
    for (int k = 0; k < modes_; ++k) {
        const float re = re_[at(k)] - heldRe_[at(k)];
        const float im = im_[at(k)] - heldIm_[at(k)];
        energy += re * re + im * im;
    }
    return energy > kSilentEnergy;
}

// Where a body that can be pressed is held, followed slowly, from block to block: ringing, it
// turns too far between blocks to be followed. (Not followRest's place: that is taken before the
// press of each sample.)
void ModalBody::followHeld(const Context& ctx) noexcept {
    const float follow = std::min(1.0f, restFollow_ * static_cast<float>(ctx.frames));
    for (int k = 0; k < modes_; ++k) {
        heldRe_[at(k)] += follow * (re_[at(k)] - heldRe_[at(k)]);
        heldIm_[at(k)] += follow * (im_[at(k)] - heldIm_[at(k)]);
    }
}

void ModalBody::fillView(BodyView& view) const noexcept {
    view.id = id;
    view.type = type;
    view.modes = modes_;
    view.pitch = setting(param::body::Pitch) * std::exp2((stale_ ? 0.0f : pitch_) / 12.0f);
    view.bend = bend_;
    for (int k = 0; k < modes_; ++k) {
        view.amplitude[at(k)] = std::sqrt(re_[at(k)] * re_[at(k)] + im_[at(k)] * im_[at(k)]);
        view.ratio[at(k)] = ratio_[at(k)];
    }
}

// The centre can be anywhere on the strip.
float ModalBody::placeOf(float position) const noexcept {
    const float centre = setting(param::body::Centre);
    return (position - centre) / std::max(centre, 1.0f - centre);
}

void ModalBody::gainsAt(float position, float width, Modes& out) const noexcept {
    table_.shapesAt(placeOf(position), out.data());
    // A wide contact can't move in step with waves narrower than itself.
    for (int k = 0; k < modes_; ++k) {
        const float w = table_.waveNumber[at(k)] * width;
        out[at(k)] *= std::exp(-0.125f * w * w);
    }
}

void ModalBody::updateFeel(Contact& c) const noexcept {
    c.compliance = 0.0f;
    for (int k = 0; k < modes_; ++k) {
        c.feel[at(k)] = c.gain[at(k)] / omega_[at(k)];
        c.compliance += c.feel[at(k)] * c.gain[at(k)] * turnIm_[at(k)] * pushScale_;
    }
}

void ModalBody::updateContact(Contact& c, const Context& ctx) noexcept {
    Toucher& t = *c.toucher;
    const bool strikeStart = t.takeStrikeStart();
    if (strikeStart) {
        c.followSamples = static_cast<int>(kFollowSeconds * ctx.sampleRate);
        c.shadowRe.fill(0.0f);
        c.shadowIm.fill(0.0f);
    }
    if (strikeStart || c.position < 0.0f) {
        gainsAt(t.position(), t.width(), c.gain);
        c.moveSamples = 0;
    } else if ((t.position() != c.position || t.width() != c.width) && (t.followsPosition() || c.followSamples > 0)) {
        Modes target;
        gainsAt(t.position(), t.width(), target);
        c.moveSamples = std::max(1, static_cast<int>(kMoveSeconds * ctx.sampleRate));
        c.correcting = c.followSamples > 0;
        for (int k = 0; k < modes_; ++k)
            c.step[at(k)] = (target[at(k)] - c.gain[at(k)]) / static_cast<float>(c.moveSamples);
    }
    c.position = t.position();
    c.width = t.width();
}

void ModalBody::updateTension(const Context& ctx) noexcept {
    if (!tense_)
        return;
    float energy = 0.0f;
    for (int k = 0; k < modes_; ++k)
        energy += re_[at(k)] * re_[at(k)] + im_[at(k)] * im_[at(k)];
    const float target = setting(param::body::Tension) * std::min(1.0f, energy / kFullHitEnergy);
    const double seconds = target > bend_ ? kBendRiseSeconds : setting(param::body::Glide) * 0.001;
    bend_ += (target - bend_) * std::min(1.0f, static_cast<float>(ctx.frames / (seconds * ctx.sampleRate)));
}

void ModalBody::updateHand(Contact& c) noexcept {
    const Toucher& t = *c.toucher;
    const float amount = t.dampingAmount();
    if (amount == c.handAmount && (amount == 0.0f || (t.position() == c.handPosition && t.width() == c.handWidth)))
        return;
    c.handAmount = amount;
    c.handPosition = t.position();
    c.handWidth = t.width();
    stale_ = true;
}

void ModalBody::updateModes() noexcept {
    const float tuned = cymbal_ ? 0.0f : setting(param::body::Overtones);
    const float decay = kSixtyDb / setting(param::body::Decay);
    const float highDamping = 2.0f * setting(param::body::HighDamping);
    for (int k = 0; k < modes_; ++k) {
        const float natural = table_.naturalRatio[at(k)];
        ratio_[at(k)] = natural * std::pow(table_.tunedRatio[at(k)] / natural, tuned);
        loss_[at(k)] = decay * std::pow(ratio_[at(k)], highDamping);
    }
    // A hand takes energy from the modes that move where it lies, and leaves the others ringing.
    for (const Contact& c : contacts_) {
        if (c.handAmount <= 0.0f)
            continue;
        for (const float offset : {-0.7f, 0.0f, 0.7f}) { // averaged over its width
            Modes shape;
            table_.shapesAt(placeOf(c.handPosition) + offset * c.handWidth, shape.data());
            for (int k = 0; k < modes_; ++k)
                loss_[at(k)] += kHandDamping * c.handAmount / 3.0f * shape[at(k)] * shape[at(k)];
        }
    }
    // Cupped, the air squeezed out of the narrowing gap takes energy from the low, round modes most.
    if (cup_ > 0.0f)
        for (int k = 0; k < modes_; ++k)
            loss_[at(k)] += kFilmLoss * cup_ / ratio_[at(k)];
}

// Runs often while Tension bends the pitch, so it uses short series instead of exp, sin and cos.
void ModalBody::updateTuning(const Context& ctx) noexcept {
    const float period = static_cast<float>(1.0 / ctx.sampleRate);
    const float base = setting(param::body::Pitch) * std::exp2(pitch_ / 12.0f);
    pushScale_ = period / (setting(param::body::Weight) * 0.001f);
    for (int k = 0; k < modes_; ++k) {
        const float hz = base * ratio_[at(k)];
        omega_[at(k)] = 2.0f * kPi * hz;
        const float audible = std::min(1.0f, std::max(0.0f, (0.45f - hz * period) * 20.0f));
        sound_[at(k)] = table_.sound[at(k)] * audible * washBoost_[at(k)];
        air_[at(k)] = table_.air[at(k)] * audible;
        if (cymbal_ && k < lowModes_) { // a cymbal's low modes are its Tone output (a cymbal moves no air)
            air_[at(k)] = sound_[at(k)];
            sound_[at(k)] = 0.0f;
        }

        const float y = 0.25f * std::min(loss_[at(k)] * period, 1.0f);
        const float root = (1.0f - y) / (1.0f + y); // exp(-2y)
        const float shrink = root * root;
        const float h = std::min(0.5f * omega_[at(k)] * period, 0.45f * kPi); // half the angle
        const float q = h * h;
        const float s = h * (1.0f - q / 6.0f * (1.0f - q / 20.0f * (1.0f - q / 42.0f * (1.0f - q / 72.0f))));
        const float c = 1.0f - q / 2.0f * (1.0f - q / 12.0f * (1.0f - q / 30.0f * (1.0f - q / 56.0f * (1.0f - q / 90.0f))));
        // Above what the sample rate can carry a mode can't be calculated: it takes no part.
        const float keep = audible > 0.0f ? shrink : 0.0f;
        turnRe_[at(k)] = keep * (1.0f - 2.0f * s * s);
        turnIm_[at(k)] = keep * 2.0f * s * c;
        if (cymbal_) // radians per sample the mode's phase drifts per unit of its noise
            wanderAngle_[at(k)] = k >= lowModes_ && keep > 0.0f ? wanderSign_[at(k)] * wanderDepth_ * omega_[at(k)] * period : 0.0f;
    }
}

void ModalBody::updateNonlinear(const Context& ctx) noexcept {
    if (!cymbal_)
        return;
    const float cascadeAmount = setting(param::cymbal::Cascade);
    const float wanderAmount = setting(param::cymbal::Wander);
    nonlinear_ = cascadeAmount > 0.0f || wanderAmount > 0.0f;

    lowModes_ = 0;
    while (lowModes_ < modes_ && ratio_[at(lowModes_)] < kCascadeSplit)
        ++lowModes_;
    // Wash decay: the high modes die within it, so each takes in a wide band of the noise and their
    // bands overlap. Ringing long, each would pick one pitch out of it: a tone.
    // A cymbal's high modes lose their energy mostly as sound, so one that dies sooner is louder:
    // what it radiates goes as loss x energy, so its sound as the square root of the loss.
    const float wash = setting(param::cymbal::WashDecay);
    washBoost_.fill(1.0f);
    if (wash < kNoWashLimit)
        for (int k = lowModes_; k < modes_; ++k) {
            const float limited = std::max(loss_[at(k)], kSixtyDb / (wash * 0.001f));
            washBoost_[at(k)] = std::sqrt(limited / loss_[at(k)]);
            loss_[at(k)] = limited;
        }
    // And a thin plate's low modes hardly radiate at all: they hold the energy, and the high modes,
    // fed by the cascade, make the sound. Heard as loud as the high ones, the low ones are a bell.
    if (cascadeAmount > 0.0f)
        for (int k = 0; k < lowModes_; ++k)
            washBoost_[at(k)] = kLowModeSound;
    // Quick high modes radiate a lot: without this a Wash decay would make the cymbal about four
    // times louder than the other instruments at the same Output level.
    if (wash < kNoWashLimit)
        for (int k = 0; k < modes_; ++k)
            washBoost_[at(k)] *= kWashLevel;
    // The noise pushes the high modes as something chattering at the edge would.
    table_.shapesAt(1.0f, noiseGain_.data());
    float total = 0.0f;
    for (int k = 0; k < modes_; ++k) {
        if (k < lowModes_)
            noiseGain_[at(k)] = 0.0f;
        total += noiseGain_[at(k)] * noiseGain_[at(k)];
    }
    // A random value -1..1 has a mean square of 1/3.
    noiseScale_ = total > 0.0f ? std::sqrt(3.0f / total) : 0.0f;
    cascadeRate_ = lowModes_ < modes_ ? cascadeAmount * cascadeAmount * kMaxCascadeRate / static_cast<float>(ctx.sampleRate) : 0.0f;
    restFollow_ = static_cast<float>(1.0 - std::exp(-2.0 * 3.14159265358979 * kRestHz / ctx.sampleRate));

    // A one-pole low-pass of noise -1..1 (mean square 1/3) has a mean square of a / (2 - a) / 3.
    wanderDepth_ = wanderAmount * kMaxWander;
    wanderFollow_ = static_cast<float>(1.0 - std::exp(-2.0 * 3.14159265358979 * kWanderHz / ctx.sampleRate));
    wanderScale_ = std::sqrt(3.0f * (2.0f - wanderFollow_) / wanderFollow_);
}

// The low modes give away a share of their energy, larger the harder they ring, and it arrives in
// the high modes as noise. On average the total stays the same.
// Only ringing counts: pressed together, a hi-hat's cymbal is held bent, and that bend is not
// energy it can give away. So each low mode is measured from where it is held (see followRest),
// and only its movement around that place shrinks.
void ModalBody::cascade() noexcept {
    float low = 0.0f;
    for (int k = 0; k < lowModes_; ++k) {
        const float swingRe = re_[at(k)] - restRe_[at(k)];
        const float swingIm = im_[at(k)] - restIm_[at(k)];
        low += swingRe * swingRe + swingIm * swingIm;
    }
    if (low < kSilentEnergy)
        return;
    const float rate = cascadeRate_ * low / (low + kCascadeEnergy);
    const float keep = std::sqrt(1.0f - rate);
    for (int k = 0; k < lowModes_; ++k) {
        re_[at(k)] = restRe_[at(k)] + keep * (re_[at(k)] - restRe_[at(k)]);
        im_[at(k)] = restIm_[at(k)] + keep * (im_[at(k)] - restIm_[at(k)]);
    }
    const Float4 push = Float4::all(noiseScale_ * std::sqrt(rate * low) * randomValue(random_));
    for (int k = 0; k < modes_; k += 4)
        (Float4::load(&re_[at(k)]) + push * Float4::load(&noiseGain_[at(k)])).store(&re_[at(k)]);
}

// Where each mode is held, followed slowly (kRestHz, well below the lowest mode): held still,
// stepping sample by sample leaves both parts of its state a little off zero.
void ModalBody::followRest() noexcept {
    const Float4 follow = Float4::all(restFollow_);
    for (int k = 0; k < modes_; k += 4) {
        const Float4 re = Float4::load(&restRe_[at(k)]);
        const Float4 im = Float4::load(&restIm_[at(k)]);
        (re + follow * (Float4::load(&re_[at(k)]) - re)).store(&restRe_[at(k)]);
        (im + follow * (Float4::load(&im_[at(k)]) - im)).store(&restIm_[at(k)]);
    }
}

// The high modes' pitches drift a little, as a hard-hit cymbal's do, so each one rings over a band
// instead of at one pitch, and the bands blend. Each sample every mode is turned a little further
// or less far, by an angle that follows one of a few slow noises (a turn keeps its energy: the
// cosine is taken a little short, so it can only lose a hair of it). Only the movement around
// where the mode is held turns: turning a held bend would make it ring.
void ModalBody::wander() noexcept {
    std::array<float, kWanderVoices> noise{};
    for (int v = 0; v < kWanderVoices; ++v) {
        float& w = wander_[at(v)];
        w += wanderFollow_ * (randomValue(random_) - w);
        noise[at(v)] = w * wanderScale_;
    }
    const Float4 voices = Float4::load(noise.data()); // mode k follows noise k % 4
    const Float4 one = Float4::all(1.0f);
    const Float4 half = Float4::all(0.5f);
    for (int k = 0; k < modes_; k += 4) {
        const Float4 angle = Float4::load(&wanderAngle_[at(k)]) * voices;
        const Float4 cosine = one - half * angle * angle;
        const Float4 restRe = Float4::load(&restRe_[at(k)]);
        const Float4 restIm = Float4::load(&restIm_[at(k)]);
        const Float4 re = Float4::load(&re_[at(k)]) - restRe;
        const Float4 im = Float4::load(&im_[at(k)]) - restIm;
        (restRe + cosine * re - angle * im).store(&re_[at(k)]);
        (restIm + cosine * im + angle * re).store(&im_[at(k)]);
    }
}

void ModalBody::process(const Context& ctx) noexcept {
    for (Contact& c : contacts_)
        updateHand(c);
    if (cymbal_) {
        float cup = 0.0f;
        for (const Contact& c : contacts_)
            cup = std::max(cup, c.toucher->cupping());
        if (cup != cup_) {
            cup_ = cup;
            stale_ = true;
        }
    }
    updateTension(ctx);
    const float pitch = ctx.pad->semitones + bend_;
    const bool retune = stale_ || std::abs(pitch - pitch_) > kRetuneStep;
    if (stale_) {
        updateModes();
        updateNonlinear(ctx);
    }
    if (retune) {
        pitch_ = pitch;
        updateTuning(ctx);
    }
    stale_ = false;

    bool touched = false;
    for (std::size_t j = 0; j < contacts_.size(); ++j) {
        Contact& c = contacts_[j];
        c.active = false;
        if (!c.toucher->pushes())
            continue;
        updateContact(c, ctx);
        if (c.toucher->touching() || c.moveSamples > 0 || c.followSamples > 0) {
            touched = true;
            updateFeel(c);
            c.active = c.toucher->touching();
            for (std::size_t i = 0; i < j; ++i) {
                c.cross[i] = 0.0f;
                if (contacts_[i].active)
                    for (int k = 0; k < modes_; ++k)
                        c.cross[i] += c.feel[at(k)] * contacts_[i].gain[at(k)] * turnIm_[at(k)] * pushScale_;
            }
        }
    }

    const bool soundIn = !soundLinks.empty();
    if (touched || soundIn || nonlinear_)
        runTouched(ctx, soundIn);
    else
        runFree(ctx);
    if (nonlinear_ && !std::isfinite(re_[0] + im_[0])) // never expected: rather silence than noise
        silence();
    if (cup_ > 0.0f || cupMix_ > 0.0f)
        cupSound(ctx);
    if (pressed_)
        followHeld(ctx);
    bool holding = pressed_;
    for (const Contact& c : contacts_)
        holding = holding || c.toucher->holds();
    if (holding)
        blockSteady(ctx);
}

// Half of a cymbal's sound comes off its underside. Cupped by the bottom cymbal, that half is
// trapped: it rings in the air between them and leaks out through the slit at the rim, muffled. And
// the bottom cymbal stops it cancelling the top side's sound, so the lows come out fuller.
void ModalBody::cupSound(const Context& ctx) noexcept {
    const auto rate = static_cast<float>(ctx.sampleRate);
    const float pitch = setting(param::body::Pitch) * std::exp2(pitch_ / 12.0f);
    const float target = cup_;
    const float rimHz = kOpenRimHz * std::pow(kRimHz / kOpenRimHz, target);
    const float rim = 1.0f - std::exp(-2.0f * kPi * std::min(rimHz, 0.45f * rate) / rate);
    const float low = 1.0f - std::exp(-2.0f * kPi * std::min(kFullerRatio * pitch, 0.45f * rate) / rate);
    const float step = (target - cupMix_) / static_cast<float>(ctx.frames);
    float mix = cupMix_;
    for (std::size_t out = 0; out < 2; ++out) {
        Cupped& c = cupped_[out];
        for (std::size_t r = 0; r < 2; ++r)
            c.ring[r].set(pitch * kAirRatio[r], kAirQ, ctx.sampleRate);
        mix = cupMix_;
        for (int i = 0; i < ctx.frames; ++i) {
            mix += step;
            const float x = sound[out][at(i)];
            const float under = 0.5f * x;
            c.rim += rim * (under - c.rim);
            const float ring = c.ring[0].next(under).band + c.ring[1].next(under).band;
            c.low += low * (x - c.low);
            sound[out][at(i)] = x + mix * (c.rim + kAirRing * ring - under + kFuller * c.low);
        }
    }
    cupMix_ = target;
    if (target == 0.0f)
        cupped_ = {}; // open again: the next cupping starts afresh
}

void ModalBody::blockSteady(const Context& ctx) noexcept {
    const float hz = std::min(100.0f, 0.25f * setting(param::body::Pitch));
    const float keep = 1.0f - 2.0f * kPi * hz / static_cast<float>(ctx.sampleRate);
    for (std::size_t out = 0; out < 2; ++out)
        for (int i = 0; i < ctx.frames; ++i) {
            const float x = sound[out][at(i)];
            steadyOut_[out] = x - steadyIn_[out] + keep * steadyOut_[out];
            steadyIn_[out] = x;
            sound[out][at(i)] = steadyOut_[out];
        }
}

void ModalBody::runFree(const Context& ctx) noexcept {
    for (int i = 0; i < ctx.frames; ++i) {
        Float4 heard = Float4::all(0.0f);
        Float4 air = Float4::all(0.0f);
        for (int k = 0; k < modes_; k += 4) {
            const Float4 re = Float4::load(&re_[at(k)]);
            const Float4 im = Float4::load(&im_[at(k)]);
            const Float4 tr = Float4::load(&turnRe_[at(k)]);
            const Float4 ti = Float4::load(&turnIm_[at(k)]);
            const Float4 newRe = tr * re - ti * im;
            (tr * im + ti * re).store(&im_[at(k)]);
            newRe.store(&re_[at(k)]);
            heard = heard + newRe * Float4::load(&sound_[at(k)]);
            air = air + newRe * Float4::load(&air_[at(k)]);
        }
        sound[0][at(i)] = heard.sum();
        sound[1][at(i)] = air.sum();
    }
}

void ModalBody::runTouched(const Context& ctx, bool soundIn) noexcept {
    auto turn = [this](Modes& reals, Modes& imags) {
        for (int k = 0; k < modes_; k += 4) {
            const Float4 re = Float4::load(&reals[at(k)]);
            const Float4 im = Float4::load(&imags[at(k)]);
            const Float4 tr = Float4::load(&turnRe_[at(k)]);
            const Float4 ti = Float4::load(&turnIm_[at(k)]);
            (tr * re - ti * im).store(&reals[at(k)]);
            (tr * im + ti * re).store(&imags[at(k)]);
        }
    };
    // to += amount * from
    auto add = [this](Modes& to, const Modes& from, float amount) {
        const Float4 a = Float4::all(amount);
        for (int k = 0; k < modes_; k += 4)
            (Float4::load(&to[at(k)]) + a * Float4::load(&from[at(k)])).store(&to[at(k)]);
    };
    auto addProduct = [this](Modes& to, const Modes& x, const Modes& y) {
        for (int k = 0; k < modes_; k += 4)
            (Float4::load(&to[at(k)]) + Float4::load(&x[at(k)]) * Float4::load(&y[at(k)])).store(&to[at(k)]);
    };
    auto dot = [this](const Modes& x, const Modes& y) {
        Float4 sum = Float4::all(0.0f);
        for (int k = 0; k < modes_; k += 4)
            sum = sum + Float4::load(&x[at(k)]) * Float4::load(&y[at(k)]);
        return sum.sum();
    };

    for (int i = 0; i < ctx.frames; ++i) {
        turn(re_, im_);
        if (nonlinear_) {
            followRest();
            if (cascadeRate_ > 0.0f)
                cascade();
            if (wanderDepth_ > 0.0f)
                wander();
        }
        if (soundIn) // air pressure, pushing the modes that move air
            add(re_, air_, in_[at(i)] * 2.0f * kPi * setting(param::body::Pitch) / static_cast<float>(ctx.sampleRate));
        for (Contact& c : contacts_) {
            const bool following = c.followSamples > 0 || (c.moveSamples > 0 && c.correcting);
            if (following)
                turn(c.shadowRe, c.shadowIm);
            if (c.moveSamples > 0) {
                if (c.correcting) {
                    addProduct(re_, c.step, c.shadowRe);
                    addProduct(im_, c.step, c.shadowIm);
                }
                add(c.gain, c.step, 1.0f);
                --c.moveSamples;
            }
            c.force = 0.0f;
            if (c.toucher->touching()) {
                float free = dot(im_, c.feel);
                for (std::size_t j = 0; &contacts_[j] != &c; ++j) // where the earlier pushes will move it
                    if (contacts_[j].active)
                        free += contacts_[j].force * c.cross[j];
                const float force = c.toucher->push(i, free, c.compliance);
                c.force = force;
                if (force != 0.0f) {
                    add(re_, c.gain, force * pushScale_);
                    if (following)
                        for (int k = 0; k < modes_; ++k)
                            c.shadowRe[at(k)] += force * pushScale_;
                }
            }
            if (c.followSamples > 0)
                --c.followSamples;
        }
        sound[0][at(i)] = dot(re_, sound_);
        sound[1][at(i)] = dot(re_, air_);
    }
}

} // namespace totem::synth
