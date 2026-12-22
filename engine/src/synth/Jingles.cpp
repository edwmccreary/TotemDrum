// A tambourine's jingles. See Nodes.h.

#include "Nodes.h"

#include <cmath>

namespace totem::synth {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kSixtyDb = 6.9077553f;
constexpr float kVelocityCurve = 1.4f; // as for the other nodes: soft playing stays soft

// The frame follows the hand like a mass on a spring, without overshooting (critically damped).
constexpr float kWristHz = 9.0f;
// The discs grip their pins: a frame speeding up or slowing down more gently than this leaves them
// where they are (m/s^2, about a fifth of gravity).
constexpr float kGrip = 2.0f;
constexpr float kAirLoss = 4.0f;          // 1/s: the discs' sliding slows by itself
constexpr float kRestitution = 0.5f;      // of a clash between two bent discs
constexpr float kWallRestitution = 0.5f;  // off the end of the slot: wood or plastic
constexpr float kWallRing = 0.6f;         // the end of a slot rings a disc less than another disc does
constexpr float kQuietClash = 0.002f;     // m/s: slower clashes are silent
constexpr float kTouching = 2e-6f;        // m: closer than this, a disc lies against something
constexpr float kLyingSeconds = 0.12f;    // a disc lying against something rings this long (they touch at their bent edges)
constexpr float kChokeSeconds = 0.015f;   // and one held by the fingers, at full Choke
constexpr float kSecondTone = 0.6f;       // the second tone rings this much shorter
constexpr float kScrape = 0.08f;          // noise per m/s of clash
constexpr float kScrapeSeconds = 0.003f;
// kg: a force linked in (newtons) shakes the frame as if it were this heavy. Lighter than the
// tambourine (about 0.3 kg): the hand holding it lets it give, and the push lands on the skin.
constexpr float kFrameMass = 0.075f;

float randomValue(std::uint32_t& state) noexcept { // -1..1
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(static_cast<std::int32_t>(state)) * (1.0f / 2147483648.0f);
}

} // namespace

Jingles::Jingles(const PatchNode& node) : Node(node) {
    // Every disc is made a little differently: pitch, the spacing of its two tones, how long it
    // rings and how loud it is. The same for the same node, so an instrument sounds the same each time.
    std::uint32_t seed = 0x9E3779B9u ^ (static_cast<std::uint32_t>(node.id) * 0x85EBCA6Bu);
    for (std::size_t d = 0; d < kMaxJingles; ++d) {
        tone_[d] = 1.0f + 0.06f * randomValue(seed);
        second_[d] = 1.52f + 0.1f * randomValue(seed);
        length_[d] = 1.0f + 0.25f * randomValue(seed);
        loud_[d] = 1.0f + 0.3f * randomValue(seed);
        x_[d] = 0.5f + 0.5f * randomValue(seed); // a share of the gap until the gap is known
    }
    for (std::size_t d = 0; d < kMaxJingles; d += 2) // a pair: the first at the lower end of the slot
        if (x_[d] > x_[d + 1])
            std::swap(x_[d], x_[d + 1]);
    gap_ = setting(param::jingles::Gap) * 0.001f;
    for (float& x : x_)
        x *= gap_;
}

void Jingles::silence() noexcept {
    re_.fill(0.0f);
    im_.fill(0.0f);
    v_.fill(0.0f);
    hit_.fill(0.0f);
    scrape_ = s1_ = s2_ = 0.0f;
    speed_ = 0.0f;
    acceleration_ = 0.0f;
    frame_ = hand_ = target_; // at rest in the hand
}

void Jingles::adopt(const Node& node) noexcept {
    const auto& o = static_cast<const Jingles&>(node);
    placed_ = o.placed_;
    hand_ = o.hand_;
    frame_ = o.frame_;
    speed_ = o.speed_;
    x_ = o.x_;
    v_ = o.v_;
    re_ = o.re_;
    im_ = o.im_;
    hit_ = o.hit_;
    scrape_ = o.scrape_;
    s1_ = o.s1_;
    s2_ = o.s2_;
    random_ = o.random_;
}

bool Jingles::sounding() const noexcept {
    if (scrape_ > 1e-6f || std::abs(speed_) > 1e-5f || std::abs(target_ - frame_) > 1e-6f)
        return true;
    for (int d = 0; d < discs_; ++d)
        if (v_[static_cast<std::size_t>(d)] != 0.0f)
            return true;
    float energy = 0.0f;
    for (std::size_t k = 0; k < re_.size(); ++k)
        energy += re_[k] * re_[k] + im_[k] * im_[k];
    return energy > 1e-10f;
}

void Jingles::settingsChanged(const Context& c) noexcept {
    rate_ = c.sampleRate;
    dt_ = static_cast<float>(1.0 / c.sampleRate);
    slots_ = static_cast<int>(setting(param::jingles::Slots)); // whole numbers
    rows_ = static_cast<int>(setting(param::jingles::Rows));
    discs_ = std::min(kMaxJingles, 2 * slots_ * rows_);
    const float gap = setting(param::jingles::Gap) * 0.001f;
    if (gap != gap_) {
        for (int d = 0; d < kMaxJingles; ++d) // the same places, in a slot of the new size
            x_[static_cast<std::size_t>(d)] *= gap / gap_;
        gap_ = gap;
    }
    target_ = setting(param::jingles::Hand) * 0.001f;
    if (!placed_) {
        placed_ = true;
        frame_ = hand_ = target_;
    }
    const float choke = setting(param::jingles::Choke);
    bounce_ = 1.0f - 0.7f * choke;
    viscous_ = kAirLoss + 60.0f * choke;
    kickScale_ = 1.0f - 0.6f * choke;
    choked_ = std::exp(-choke * kSixtyDb / kChokeSeconds * dt_);
    lying_ = std::exp(-kSixtyDb / kLyingSeconds * dt_);
    scrapeDecay_ = std::exp(-dt_ / kScrapeSeconds);
    // The scrape: band-passed around the discs' upper tones.
    const float hz = std::min(1.4f * setting(param::jingles::Tone), 0.45f * static_cast<float>(c.sampleRate));
    bandG_ = std::tan(kPi * hz * dt_);
    bandK_ = 1.0f / 1.2f;
    bandA1_ = 1.0f / (1.0f + bandG_ * (bandG_ + bandK_));
    bandA2_ = bandG_ * bandA1_;
    bandA3_ = bandG_ * bandA2_;
    if (setting(param::jingles::Tone) != tunedTone_ || setting(param::jingles::Ring) != tunedRing_ || c.sampleRate != tunedRate_)
        updateTuning();
}

void Jingles::updateTuning() noexcept {
    tunedTone_ = setting(param::jingles::Tone);
    tunedRing_ = setting(param::jingles::Ring);
    tunedRate_ = rate_;
    const auto rate = static_cast<float>(rate_);
    for (std::size_t d = 0; d < kMaxJingles; ++d)
        for (std::size_t m = 0; m < kModes; ++m) {
            const float hz = tunedTone_ * tone_[d] * (m == 0 ? 1.0f : second_[d]);
            const float seconds = 0.001f * tunedRing_ * length_[d] * (m == 0 ? 1.0f : kSecondTone);
            const float angle = std::min(2.0f * kPi * hz / rate, 2.8f);
            const float shrink = std::exp(-kSixtyDb / seconds / rate);
            turnRe_[d * kModes + m] = shrink * std::cos(angle);
            turnIm_[d * kModes + m] = shrink * std::sin(angle);
        }
}

void Jingles::trigger(float velocity, const Context&) noexcept {
    // The hand hits the tambourine: the frame is thrown away from it, and the discs, sliding on
    // their pins, are left behind.
    const float jolt = setting(param::jingles::Jolt) * std::pow(velocity, kVelocityCurve);
    speed_ += jolt;
    for (int d = 0; d < discs_; ++d)
        v_[static_cast<std::size_t>(d)] -= jolt;
}

// A clash at `speed` m/s; `direction` +1 = the disc was pushed towards the upper end of its slot.
void Jingles::ring(int disc, float speed, float direction) noexcept {
    if (speed < kQuietClash)
        return;
    const auto d = static_cast<std::size_t>(disc);
    hit_[d] = std::max(hit_[d], speed);
    const float kick = direction * speed * kKick * kickScale_ * loud_[d];
    re_[d * kModes] += kick;
    re_[d * kModes + 1] += 0.7f * kick;
    scrape_ += kScrape * speed * kickScale_;
}

void Jingles::process(const Context& c) noexcept {
    const auto frames = static_cast<std::size_t>(c.frames);
    const float handStep = (target_ - hand_) / static_cast<float>(c.frames);
    const float w = 2.0f * kPi * kWristHz;
    const float gap = gap_;
    const int pairs = discs_ / 2;
    for (std::size_t i = 0; i < frames; ++i) {
        // The frame, following the hand.
        hand_ += handStep;
        // A force linked in (a thumb sticking and slipping on the skin) shakes it too.
        const float a = w * w * (hand_ - frame_) - 2.0f * w * speed_ + in_[i] / kFrameMass;
        speed_ += a * dt_;
        frame_ += speed_ * dt_;
        if (std::abs(a) > std::abs(acceleration_))
            acceleration_ = a;

        // The discs: left behind as the frame moves, unless they grip their pins.
        const float slow = kGrip * dt_;
        const float keep = 1.0f - viscous_ * dt_;
        for (int d = 0; d < discs_; ++d) {
            const auto k = static_cast<std::size_t>(d);
            float v = v_[k] - a * dt_;
            v = std::abs(v) <= slow ? 0.0f : v - std::copysign(slow, v);
            v *= keep;
            v_[k] = v;
            x_[k] += v * dt_;
        }
        // Clashes: the pair with each other, and with the ends of the slot. Again, for a pair
        // pressed together against one end: the end's push goes on through to the other disc.
        for (int p = 0; p < pairs; ++p) {
            const auto d0 = static_cast<std::size_t>(2 * p), d1 = d0 + 1;
            for (int pass = 0; pass < 3; ++pass) {
                if (x_[d0] > x_[d1]) {
                    const float mid = 0.5f * (x_[d0] + x_[d1]);
                    x_[d0] = x_[d1] = mid;
                    const float closing = v_[d0] - v_[d1];
                    if (closing > 0.0f) {
                        const float centre = 0.5f * (v_[d0] + v_[d1]);
                        v_[d0] = centre - 0.5f * kRestitution * bounce_ * closing;
                        v_[d1] = centre + 0.5f * kRestitution * bounce_ * closing;
                        ring(2 * p, closing, -1.0f);
                        ring(2 * p + 1, closing, 1.0f);
                    }
                }
                if (x_[d0] < 0.0f) {
                    x_[d0] = 0.0f;
                    if (v_[d0] < 0.0f) {
                        ring(2 * p, -v_[d0] * kWallRing, 1.0f);
                        v_[d0] = -v_[d0] * kWallRestitution * bounce_;
                    }
                }
                if (x_[d1] > gap) {
                    x_[d1] = gap;
                    if (v_[d1] > 0.0f) {
                        ring(2 * p + 1, v_[d1] * kWallRing, -1.0f);
                        v_[d1] = -v_[d1] * kWallRestitution * bounce_;
                    }
                }
            }
            x_[d0] = std::clamp(x_[d0], 0.0f, gap);
            x_[d1] = std::clamp(x_[d1], x_[d0], gap);
        }
        // The rings, shorter for a disc lying against something.
        float out = 0.0f;
        for (int d = 0; d < discs_; ++d) {
            const auto k = static_cast<std::size_t>(d);
            const auto other = k ^ 1u;
            const bool lying = (k % 2 == 0 ? x_[k] <= kTouching : x_[k] >= gap - kTouching) ||
                               std::abs(x_[other] - x_[k]) <= kTouching;
            const float shrink = (lying ? lying_ : 1.0f) * choked_;
            for (std::size_t m = k * kModes; m < (k + 1) * kModes; ++m) {
                const float re = shrink * (turnRe_[m] * re_[m] - turnIm_[m] * im_[m]);
                im_[m] = shrink * (turnRe_[m] * im_[m] + turnIm_[m] * re_[m]);
                re_[m] = re;
                out += re;
            }
        }
        // The scrape.
        scrape_ *= scrapeDecay_;
        const float x = scrape_ * randomValue(random_);
        const float v3 = x - s2_;
        const float v1 = bandA1_ * s1_ + bandA2_ * v3;
        const float v2 = s2_ + bandA2_ * s1_ + bandA3_ * v3;
        s1_ = 2.0f * v1 - s1_;
        s2_ = 2.0f * v2 - s2_;
        sound[0][i] = out + bandK_ * v1;
    }
    hand_ = target_;
}

void Jingles::fillView(JinglesView& view) noexcept {
    view.id = id;
    view.slots = slots_;
    view.rows = rows_;
    view.gap = gap_ * 1000.0f;
    view.hand = target_ * 1000.0f;
    view.frame = frame_ * 1000.0f;
    view.acceleration = acceleration_;
    acceleration_ = 0.0f;
    view.choke = setting(param::jingles::Choke);
    for (std::size_t d = 0; d < kMaxJingles; ++d) {
        const bool used = static_cast<int>(d) < discs_;
        view.place[d] = used && gap_ > 0.0f ? x_[d] / gap_ : 0.0f;
        float energy = 0.0f;
        for (std::size_t m = d * kModes; m < (d + 1) * kModes; ++m)
            energy += re_[m] * re_[m] + im_[m] * im_[m];
        view.ring[d] = used ? std::sqrt(energy) / kKick : 0.0f;
        view.hit[d] = used ? hit_[d] : 0.0f;
        hit_[d] = 0.0f;
    }
}

} // namespace totem::synth
