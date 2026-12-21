#include "totem/engine/Effects.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {

constexpr float kPi = 3.14159265f;
constexpr const char* kOffOn[] = {"Off", "On"};
constexpr const char* kNoteNames[] = {"1/32", "1/16 T", "1/16", "1/16 D", "1/8 T", "1/8", "1/8 D",
                                      "1/4 T", "1/4", "1/4 D", "1/2 T", "1/2", "1/2 D", "1/1"};
static_assert(std::size(kNoteNames) == std::size(kDelayNotes));

constexpr EffectParamInfo kDelayParams[] = {
    {"Sync", "", 0.0f, 1.0f, 1.0f, false, kOffOn},
    {"Time", "ms", 1.0f, 2000.0f, 375.0f, true},
    {"Note", "", 0.0f, static_cast<float>(std::size(kNoteNames) - 1), 6.0f, false, kNoteNames}, // 1/8 dotted
    {"Feedback", "", 0.0f, 0.95f, 0.4f},
    {"Tone", "Hz", 500.0f, 18000.0f, 6000.0f, true},
    {"Ping-pong", "", 0.0f, 1.0f, 0.0f, false, kOffOn},
    {"Mix", "", 0.0f, 1.0f, 0.3f},
};
constexpr EffectParamInfo kReverbParams[] = {
    {"Size", "", 0.0f, 1.0f, 0.5f},
    {"Decay", "s", 0.2f, 20.0f, 1.5f, true},
    {"Tone", "Hz", 1000.0f, 18000.0f, 6000.0f, true},
    {"Pre-delay", "ms", 0.0f, 200.0f, 10.0f},
    {"Width", "", 0.0f, 1.0f, 1.0f},
    {"Mix", "", 0.0f, 1.0f, 0.25f},
};
const EffectInfo kEffects[] = {
    {"None", {}},
    {"Delay", kDelayParams},
    {"Reverb", kReverbParams},
};
static_assert(std::size(kEffects) == static_cast<std::size_t>(EffectType::Count));

int powerOfTwoAtLeast(double samples) {
    int size = 1;
    while (size < samples)
        size *= 2;
    return size;
}

// Reads a circular buffer (size a power of two) `position` samples in, between two samples.
float readAt(const std::vector<float>& line, int mask, float position) noexcept {
    const float floor = std::floor(position);
    const int i = static_cast<int>(floor);
    const float frac = position - floor;
    const float a = line[static_cast<std::size_t>(i & mask)];
    const float b = line[static_cast<std::size_t>((i + 1) & mask)];
    return a + (b - a) * frac;
}

float lowpassCoefficient(float hz, double sampleRate) {
    return 1.0f - std::exp(-2.0f * kPi * hz / static_cast<float>(sampleRate));
}

// Mix: 0 = only the sound itself, 0.5 = both in full, 1 = only the effect.
float dryGain(float mix) { return std::min(1.0f, 2.0f * (1.0f - mix)); }
float wetGain(float mix) { return std::min(1.0f, 2.0f * mix); }

// --- Delay ----------------------------------------------------------------------------------------

class Delay final : public Effect {
public:
    Delay(const EffectSettings& settings, double sampleRate) : sampleRate_(sampleRate) {
        const int size = powerOfTwoAtLeast(kMaxDelaySeconds * sampleRate + 4.0);
        left_.assign(static_cast<std::size_t>(size), 0.0f);
        right_.assign(static_cast<std::size_t>(size), 0.0f);
        mask_ = size - 1;
        params_ = settings.params;
        glide_ = 1.0f - std::exp(-1.0f / (0.05f * static_cast<float>(sampleRate))); // 50 ms to a new time
    }

    void setParam(int param, float value) noexcept override {
        if (param >= 0 && param < kMaxEffectParams)
            params_[static_cast<std::size_t>(param)] = value;
    }

    int memory() const noexcept override { return static_cast<int>(kMaxDelaySeconds * sampleRate_); }

    void process(float* l, float* r, int numFrames, const EffectContext& context) noexcept override {
        const bool synced = params_[delay::Sync] >= 0.5f;
        const auto note = static_cast<std::size_t>(
            std::clamp(static_cast<int>(params_[delay::Note]), 0, static_cast<int>(std::size(kDelayNotes)) - 1));
        const double samples = synced ? kDelayNotes[note].beats * context.samplesPerBeat
                                      : params_[delay::Time] * 0.001 * sampleRate_;
        const auto target = static_cast<float>(std::clamp(samples, 1.0, kMaxDelaySeconds * sampleRate_));
        if (time_ <= 0.0f)
            time_ = target;
        const float feedback = std::clamp(params_[delay::Feedback], 0.0f, 0.95f);
        const float tone = lowpassCoefficient(params_[delay::Tone], sampleRate_);
        const bool pingPong = params_[delay::PingPong] >= 0.5f;
        const float dry = dryGain(params_[delay::Mix]), wet = wetGain(params_[delay::Mix]);

        for (int i = 0; i < numFrames; ++i) {
            time_ += glide_ * (target - time_);
            const float at = static_cast<float>(write_) - time_;
            toneL_ += tone * (readAt(left_, mask_, at) - toneL_);
            toneR_ += tone * (readAt(right_, mask_, at) - toneR_);
            const float inL = l[i], inR = r[i];
            const auto w = static_cast<std::size_t>(write_);
            if (pingPong) { // the sound starts on the left, and each echo crosses over
                left_[w] = 0.5f * (inL + inR) + feedback * toneR_;
                right_[w] = feedback * toneL_;
            } else {
                left_[w] = inL + feedback * toneL_;
                right_[w] = inR + feedback * toneR_;
            }
            write_ = (write_ + 1) & mask_;
            l[i] = dry * inL + wet * toneL_;
            r[i] = dry * inR + wet * toneR_;
        }
    }

private:
    double sampleRate_;
    std::array<float, kMaxEffectParams> params_{};
    std::vector<float> left_, right_;
    int mask_ = 0;
    int write_ = 0;
    float time_ = 0.0f; // samples, gliding to a new setting so it doesn't click
    float glide_ = 0.0f;
    float toneL_ = 0.0f, toneR_ = 0.0f;
};

// --- Reverb ---------------------------------------------------------------------------------------
// Four all-pass filters smear the sound, then eight delay lines feed back into each other through
// a Hadamard matrix (a feedback delay network). Each line loses the highs above Tone and is
// turned down just enough that the tail dies away by 60 dB in Decay seconds.

class Reverb final : public Effect {
public:
    static constexpr int kLines = 8;
    static constexpr int kDiffusers = 4;
    static constexpr float kLineMs[kLines] = {31.7f, 37.3f, 41.9f, 47.3f, 53.1f, 59.7f, 67.1f, 73.9f};
    static constexpr float kDiffuserMs[kDiffusers] = {4.77f, 3.59f, 12.73f, 9.31f};
    static constexpr float kLargest = 2.0f; // Size 1: lines this many times kLineMs

    Reverb(const EffectSettings& settings, double sampleRate) : sampleRate_(sampleRate) {
        params_ = settings.params;
        const int lineSize = powerOfTwoAtLeast(kLargest * kLineMs[kLines - 1] * 0.001 * sampleRate + 4.0);
        for (auto& line : lines_)
            line.assign(static_cast<std::size_t>(lineSize), 0.0f);
        lineMask_ = lineSize - 1;
        for (int d = 0; d < kDiffusers; ++d) {
            const auto length = static_cast<int>(kDiffuserMs[d] * 0.001 * sampleRate);
            diffusers_[static_cast<std::size_t>(d)].line.assign(static_cast<std::size_t>(std::max(1, length)), 0.0f);
        }
        const int preSize = powerOfTwoAtLeast(0.2 * sampleRate + 4.0);
        pre_.assign(static_cast<std::size_t>(preSize), 0.0f);
        preMask_ = preSize - 1;
        for (int i = 0; i < kLines; ++i)
            length_[static_cast<std::size_t>(i)] = targetLength(i);
    }

    void setParam(int param, float value) noexcept override {
        if (param >= 0 && param < kMaxEffectParams)
            params_[static_cast<std::size_t>(param)] = value;
    }

    int memory() const noexcept override {
        // The pre-delay, the smearing and the longest line: the tail itself is heard as it goes.
        return static_cast<int>((0.2 + 0.031 + kLargest * kLineMs[kLines - 1] * 0.001) * sampleRate_);
    }

    void process(float* l, float* r, int numFrames, const EffectContext&) noexcept override {
        const float decay = std::max(0.05f, params_[reverb::Decay]);
        const float tone = lowpassCoefficient(params_[reverb::Tone], sampleRate_);
        const float preDelay = std::clamp(params_[reverb::PreDelay], 0.0f, 200.0f) * 0.001f * static_cast<float>(sampleRate_);
        const float width = std::clamp(params_[reverb::Width], 0.0f, 1.0f);
        const float dry = dryGain(params_[reverb::Mix]), wet = wetGain(params_[reverb::Mix]);
        std::array<float, kLines> target{}, loss{};
        for (int i = 0; i < kLines; ++i) {
            target[static_cast<std::size_t>(i)] = targetLength(i);
            loss[static_cast<std::size_t>(i)] =
                std::pow(10.0f, -3.0f * length_[static_cast<std::size_t>(i)] / (decay * static_cast<float>(sampleRate_)));
        }
        constexpr float kMix = 0.35355339f; // 1 / sqrt(8): the Hadamard matrix keeps the energy
        constexpr float kOut = 0.5f;

        for (int f = 0; f < numFrames; ++f) {
            // Pre-delay, then smear.
            pre_[static_cast<std::size_t>(preWrite_)] = 0.5f * (l[f] + r[f]);
            float x = pre_[static_cast<std::size_t>((preWrite_ - static_cast<int>(preDelay)) & preMask_)];
            preWrite_ = (preWrite_ + 1) & preMask_;
            for (Diffuser& d : diffusers_) {
                const float delayed = d.line[static_cast<std::size_t>(d.at)];
                const float v = x + 0.6f * delayed;
                d.line[static_cast<std::size_t>(d.at)] = v;
                d.at = (d.at + 1) % static_cast<int>(d.line.size());
                x = delayed - 0.6f * v;
            }

            std::array<float, kLines> y{};
            for (std::size_t i = 0; i < kLines; ++i) {
                length_[i] += 0.0005f * (target[i] - length_[i]); // a new Size glides in
                const float v = readAt(lines_[i], lineMask_, static_cast<float>(write_) - length_[i]);
                damp_[i] += tone * (v - damp_[i]);
                y[i] = damp_[i] * loss[i];
            }
            const float outL = y[0] - y[1] + y[2] - y[3] + y[4] - y[5] + y[6] - y[7];
            const float outR = y[0] + y[1] - y[2] - y[3] + y[4] + y[5] - y[6] - y[7];
            // Fast Hadamard transform of y.
            for (std::size_t h = 1; h < kLines; h *= 2)
                for (std::size_t i = 0; i < kLines; i += 2 * h)
                    for (std::size_t j = i; j < i + h; ++j) {
                        const float a = y[j], b = y[j + h];
                        y[j] = a + b;
                        y[j + h] = a - b;
                    }
            for (std::size_t i = 0; i < kLines; ++i)
                lines_[i][static_cast<std::size_t>(write_)] = kMix * y[i] + x;
            write_ = (write_ + 1) & lineMask_;

            const float mid = 0.5f * (outL + outR), side = 0.5f * (outL - outR) * width;
            l[f] = dry * l[f] + wet * kOut * (mid + side);
            r[f] = dry * r[f] + wet * kOut * (mid - side);
        }
    }

private:
    float targetLength(int line) const noexcept {
        const float size = std::clamp(params_[reverb::Size], 0.0f, 1.0f);
        const float scale = 0.35f + (kLargest - 0.35f) * size;
        return scale * kLineMs[line] * 0.001f * static_cast<float>(sampleRate_);
    }

    struct Diffuser {
        std::vector<float> line;
        int at = 0;
    };

    double sampleRate_;
    std::array<float, kMaxEffectParams> params_{};
    std::array<std::vector<float>, kLines> lines_;
    int lineMask_ = 0;
    int write_ = 0;
    std::array<float, kLines> length_{};
    std::array<float, kLines> damp_{};
    std::array<Diffuser, kDiffusers> diffusers_;
    std::vector<float> pre_;
    int preMask_ = 0;
    int preWrite_ = 0;
};

} // namespace

const EffectInfo& effectInfo(EffectType type) noexcept {
    const auto i = static_cast<std::size_t>(type);
    return kEffects[i < std::size(kEffects) ? i : 0];
}

EffectSettings makeEffect(EffectType type, EffectPlace place) {
    EffectSettings e;
    e.type = type;
    e.place = place;
    const auto params = effectInfo(type).params;
    for (std::size_t p = 0; p < params.size(); ++p)
        e.params[p] = params[p].initial;
    return e;
}

float clampEffectParam(EffectType type, int param, float value) noexcept {
    const auto params = effectInfo(type).params;
    if (param < 0 || param >= static_cast<int>(params.size()) || !std::isfinite(value))
        return 0.0f;
    const EffectParamInfo& info = params[static_cast<std::size_t>(param)];
    value = std::clamp(value, info.min, info.max);
    return info.choices.empty() ? value : std::round(value);
}

EffectChain::EffectChain(const PadEffects& effects, double sampleRate) {
    for (std::size_t s = 0; s < effects.size(); ++s) {
        const EffectSettings& e = effects[s];
        slots_[s].place = e.place;
        if (!e.on)
            continue;
        if (e.type == EffectType::Delay)
            slots_[s].effect = std::make_unique<Delay>(e, sampleRate);
        else if (e.type == EffectType::Reverb)
            slots_[s].effect = std::make_unique<Reverb>(e, sampleRate);
    }
}

bool EffectChain::empty() const noexcept {
    return std::none_of(slots_.begin(), slots_.end(), [](const Slot& s) { return s.effect != nullptr; });
}

bool EffectChain::has(EffectPlace place) const noexcept {
    return std::any_of(slots_.begin(), slots_.end(), [place](const Slot& s) { return s.effect != nullptr && s.place == place; });
}

void EffectChain::setParam(int slot, int param, float value) noexcept {
    if (slot >= 0 && slot < kEffectSlots)
        if (Effect* effect = slots_[static_cast<std::size_t>(slot)].effect.get())
            effect->setParam(param, value);
}

void EffectChain::process(EffectPlace place, float* l, float* r, int numFrames, const EffectContext& context) noexcept {
    for (Slot& slot : slots_) {
        if (slot.effect == nullptr || slot.place != place)
            continue;
        bool silent = true;
        for (int i = 0; i < numFrames && silent; ++i)
            silent = l[i] == 0.0f && r[i] == 0.0f;
        if (silent && slot.silentFor > slot.effect->memory())
            continue; // nothing in it can still come out: it rests, and its output is the silence
        slot.effect->process(l, r, numFrames, context);
        float peak = 0.0f;
        if (silent)
            for (int i = 0; i < numFrames; ++i)
                peak = std::max({peak, std::abs(l[i]), std::abs(r[i])});
        slot.silentFor = silent && peak < 1e-6f ? slot.silentFor + numFrames : 0;
    }
}

std::unique_ptr<EffectChain> makeEffectChain(const PadEffects& effects, double sampleRate) {
    auto chain = std::make_unique<EffectChain>(effects, sampleRate);
    return chain->empty() ? nullptr : std::move(chain);
}

} // namespace totem
