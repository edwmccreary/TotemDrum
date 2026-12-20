#include "Nodes.h"
#include "Simd.h"

#include <algorithm>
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
constexpr float kMaxCascadeRate = 30.0f;   // 1/s
constexpr float kCascadeEnergy = 0.005f;   // (m/s)^2, summed over the low modes: a gentle hit
constexpr double kRestHz = 20.0;           // how quickly the place a low mode is held at is followed
constexpr float kNoWashLimit = 999.0f;     // ms: Wash decay at its top leaves the high modes alone
constexpr float kLowModeSound = 0.1f;      // with a Wash decay: how loud the low modes are heard
// Coupling: at full Coupling, a mix of the bending of kCouplingDepth pushes back as hard as the
// lowest mode's own stiffness does. A mode bends the plate as its wave number to the power
// kCouplingSharpness: 1 would be its curvature, but that sends the energy straight to the
// highest modes; 0.5 lets the middle ones take part.
constexpr float kCouplingDepth = 1e-5f;    // m
constexpr float kCouplingStrength = 1.0f;
constexpr float kCouplingSharpness = 0.5f;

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
    // The way the plate's stretching links the modes, made up but the same every time: each
    // projection is a different mix of all of them, so every mode can pass energy to every other.
    std::uint32_t state = 0x1234567u;
    const float size = 1.0f / std::sqrt(static_cast<float>(modes_));
    for (int k = 0; k < modes_; ++k) {
        waveRatio_[at(k)] = std::pow(table_.waveNumber[at(k)] / table_.waveNumber[0], kCouplingSharpness);
        for (int r = 0; r < kProjections; ++r) {
            projectA_[at(r)][at(k)] = size * randomSign(state);
            projectB_[at(r)][at(k)] = size * randomSign(state);
        }
    }
}

void ModalBody::addToucher(Toucher* t) {
    t->body = this;
    contacts_.emplace_back().toucher = t;
    pressed_ = pressed_ || t->type == NodeType::Stop || t->type == NodeType::ForceInput;
}

void ModalBody::silence() noexcept {
    re_.fill(0.0f);
    im_.fill(0.0f);
    bend_ = 0.0f;
    psi_ = 0.0f;
    lowRestRe_.fill(0.0f);
    lowRestIm_.fill(0.0f);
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
    psi_ = old.psi_;
    lowRestRe_ = old.lowRestRe_;
    lowRestIm_ = old.lowRestIm_;
    steadyIn_ = old.steadyIn_;
    steadyOut_ = old.steadyOut_;
    for (Contact& c : contacts_)
        for (const Contact& o : old.contacts_)
            if (o.toucher->id == c.toucher->id && o.toucher->type == c.toucher->type) {
                Toucher* own = c.toucher;
                c = o;
                c.toucher = own;
            }
}

bool ModalBody::sounding() const noexcept {
    float energy = 0.0f;
    for (int k = 0; k < modes_; ++k)
        energy += re_[at(k)] * re_[at(k)] + im_[at(k)] * im_[at(k)];
    return energy > kSilentEnergy;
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
        if (cymbal_) {
            // A steady push of 1 N/kg for one sample: velocity sin(wT)/w, displacement (1 - cos(wT))/w^2.
            const float w = omega_[at(k)];
            const float on = keep > 0.0f ? waveRatio_[at(k)] : 0.0f;
            curve_[at(k)] = on / w;
            pushRe_[at(k)] = on * 2.0f * s * c / w;
            pushIm_[at(k)] = on * 2.0f * s * s / w;
            pushBend_[at(k)] = on * on * 2.0f * s * s / (w * w);
        }
    }
}

void ModalBody::updateNonlinear(const Context& ctx) noexcept {
    if (!cymbal_)
        return;
    const float cascadeAmount = setting(param::cymbal::Cascade);
    const float couplingAmount = setting(param::cymbal::Coupling);
    nonlinear_ = cascadeAmount > 0.0f || couplingAmount > 0.0f;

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
    if (wash < kNoWashLimit)
        for (int k = 0; k < lowModes_; ++k)
            washBoost_[at(k)] = kLowModeSound;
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
    cascadeRate_ = lowModes_ < modes_ ? cascadeAmount * kMaxCascadeRate / static_cast<float>(ctx.sampleRate) : 0.0f;
    restFollow_ = static_cast<float>(1.0 - std::exp(-2.0 * 3.14159265358979 * kRestHz / ctx.sampleRate));

    const float omega = 2.0f * kPi * setting(param::body::Pitch);
    coupling_ = couplingAmount * couplingAmount * kCouplingStrength * omega * omega / (kCouplingDepth * kCouplingDepth);
}

// The low modes give away a share of their energy, larger the harder they ring, and it arrives in
// the high modes as noise. On average the total stays the same.
// Only ringing counts: pressed together, a hi-hat's cymbal is held bent, and that bend is not
// energy it can give away. So each low mode is measured from where it is held (its state followed
// slowly: held still, stepping sample by sample leaves both parts a little off zero), and only its
// movement around that place shrinks.
void ModalBody::cascade() noexcept {
    float low = 0.0f;
    for (int k = 0; k < lowModes_; ++k) {
        float& restRe = lowRestRe_[at(k)];
        float& restIm = lowRestIm_[at(k)];
        restRe += restFollow_ * (re_[at(k)] - restRe);
        restIm += restFollow_ * (im_[at(k)] - restIm);
        const float swingRe = re_[at(k)] - restRe;
        const float swingIm = im_[at(k)] - restIm;
        low += swingRe * swingRe + swingIm * swingIm;
    }
    if (low < kSilentEnergy)
        return;
    const float rate = cascadeRate_ * low / (low + kCascadeEnergy);
    const float keep = std::sqrt(1.0f - rate);
    for (int k = 0; k < lowModes_; ++k) {
        re_[at(k)] = lowRestRe_[at(k)] + keep * (re_[at(k)] - lowRestRe_[at(k)]);
        im_[at(k)] = lowRestIm_[at(k)] + keep * (im_[at(k)] - lowRestIm_[at(k)]);
    }
    const Float4 push = Float4::all(noiseScale_ * std::sqrt(rate * low) * randomValue(random_));
    for (int k = 0; k < modes_; k += 4)
        (Float4::load(&re_[at(k)]) + push * Float4::load(&noiseGain_[at(k)])).store(&re_[at(k)]);
}

// The bent plate stretches, and the stretching pushes back on every mode: a stiffness that grows
// with the square of the bending, as in the von Karman plate, but through a few mixes of the modes
// instead of all of their pairs. It stores energy and gives it back, so it only moves energy
// between the modes: towards the high ones, which are many.
// Stored energy per kg: (coupling/2) sum over r of (a_r b_r)^2, a_r and b_r two mixes of the bending.
// Stepped with psi = sqrt(2 x stored + a little): the push over the sample is -dpsi/dq x the mean of
// psi before and after, and psi moves by dpsi/dq x how far the modes moved. Then the energy psi
// stores is exactly the work the push does, so it can never run away.
void ModalBody::coupleBefore() noexcept {
    constexpr float kLittle = 1e-12f; // (m/s)^2
    Modes bend;
    for (int k = 0; k < modes_; k += 4)
        (Float4::load(&im_[at(k)]) * Float4::load(&curve_[at(k)])).store(&bend[at(k)]);
    std::array<float, kProjections> pushA{}, pushB{};
    float stored = 0.0f;
    for (int r = 0; r < kProjections; ++r) {
        Float4 sumA = Float4::all(0.0f);
        Float4 sumB = Float4::all(0.0f);
        for (int k = 0; k < modes_; k += 4) {
            const Float4 b = Float4::load(&bend[at(k)]);
            sumA = sumA + b * Float4::load(&projectA_[at(r)][at(k)]);
            sumB = sumB + b * Float4::load(&projectB_[at(r)][at(k)]);
        }
        const float a = sumA.sum();
        const float b = sumB.sum();
        stored += 0.5f * coupling_ * a * a * b * b;
        pushA[at(r)] = coupling_ * a * b * b;
        pushB[at(r)] = coupling_ * a * a * b;
    }
    // The stretching's push on each mode, per unit of bending: dV/dbend.
    for (int k = 0; k < modes_; k += 4) {
        Float4 push = Float4::all(0.0f);
        for (int r = 0; r < kProjections; ++r)
            push = push + Float4::all(pushA[at(r)]) * Float4::load(&projectA_[at(r)][at(k)]) +
                   Float4::all(pushB[at(r)]) * Float4::load(&projectB_[at(r)][at(k)]);
        push.store(&stretchPush_[at(k)]);
    }
    psiRef_ = std::sqrt(2.0f * stored + kLittle);
    imBefore_ = im_;
}

void ModalBody::coupleAfter() noexcept {
    Float4 moved = Float4::all(0.0f); // dpsi/dq x how far the turn moved the modes, times psiRef
    Float4 give = Float4::all(0.0f);  // how much a push of psi moves psi back, times psiRef^2
    for (int k = 0; k < modes_; k += 4) {
        const Float4 p = Float4::load(&stretchPush_[at(k)]);
        moved = moved + p * Float4::load(&curve_[at(k)]) * (Float4::load(&im_[at(k)]) - Float4::load(&imBefore_[at(k)]));
        give = give + p * p * Float4::load(&pushBend_[at(k)]);
    }
    const float d = moved.sum() / psiRef_;
    const float g = 0.5f * give.sum() / (psiRef_ * psiRef_);
    const float next = (psi_ * (1.0f - g) + d) / (1.0f + g);
    const Float4 scale = Float4::all(-0.5f * (next + psi_) / psiRef_);
    psi_ = next;
    for (int k = 0; k < modes_; k += 4) {
        const Float4 p = scale * Float4::load(&stretchPush_[at(k)]);
        (Float4::load(&re_[at(k)]) + p * Float4::load(&pushRe_[at(k)])).store(&re_[at(k)]);
        (Float4::load(&im_[at(k)]) + p * Float4::load(&pushIm_[at(k)])).store(&im_[at(k)]);
    }
}

void ModalBody::process(const Context& ctx) noexcept {
    for (Contact& c : contacts_)
        updateHand(c);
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
    if (pressed_)
        blockSteady(ctx);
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
        const bool coupled = nonlinear_ && coupling_ > 0.0f;
        if (coupled)
            coupleBefore();
        turn(re_, im_);
        if (nonlinear_ && cascadeRate_ > 0.0f)
            cascade();
        if (coupled)
            coupleAfter();
        if (soundIn) // air pressure, pushing the modes that move air
            add(re_, air_, in_[at(i)] * 2.0f * kPi * setting(param::body::Pitch) / static_cast<float>(ctx.sampleRate));
        for (Contact& c : contacts_) {
            const bool following = c.followSamples > 0 || c.moveSamples > 0;
            if (following)
                turn(c.shadowRe, c.shadowIm);
            if (c.moveSamples > 0) {
                addProduct(re_, c.step, c.shadowRe);
                addProduct(im_, c.step, c.shadowIm);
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
