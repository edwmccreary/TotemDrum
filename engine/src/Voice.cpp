#include "totem/engine/Voice.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kPressureSmoothingSeconds = 0.005;
} // namespace

void Voice::start(const StartParams& p) noexcept {
    sample_ = p.sample;
    pad_ = p.pad;
    order_ = p.order;
    if (sample_ == nullptr || sample_->numFrames <= 0) {
        kill();
        return;
    }

    const PadSettings& s = p.settings;
    const double sr = p.outputSampleRate;

    position_ = 0.0;
    increment_ = (sample_->sampleRate / sr) * std::pow(2.0, s.tuneSemitones / 12.0);

    const float velocity = std::clamp(p.velocity, 0.0f, 1.0f);
    const float velocityGain = 1.0f - s.velocitySensitivity + s.velocitySensitivity * velocity;
    const float level = s.gain * velocityGain;
    const double angle = (s.pan + 1.0) * 0.25 * kPi; // equal-power pan
    gainL_ = static_cast<float>(level * std::cos(angle));
    gainR_ = static_cast<float>(level * std::sin(angle));

    const double attackSamples = s.attackMs * 0.001 * sr;
    if (attackSamples < 1.0) {
        env_ = 1.0f;
        stage_ = Stage::Sustain;
    } else {
        env_ = 0.0f;
        attackStep_ = static_cast<float>(1.0 / attackSamples);
        stage_ = Stage::Attack;
    }
    releaseStep_ = static_cast<float>(1.0 / std::max(1.0, s.releaseMs * 0.001 * sr));

    pressureAmount_ = s.pressureToGain;
    pressure_ = pressureTarget_ = velocity;
    pressureCoeff_ = static_cast<float>(1.0 - std::exp(-1.0 / (kPressureSmoothingSeconds * sr)));
}

void Voice::release() noexcept {
    if (stage_ != Stage::Off)
        stage_ = Stage::Release;
}

void Voice::kill() noexcept {
    stage_ = Stage::Off;
    sample_ = nullptr;
    pad_ = -1;
}

void Voice::setPressure(float pressure) noexcept { pressureTarget_ = std::clamp(pressure, 0.0f, 1.0f); }

void Voice::render(float* outL, float* outR, int numFrames) noexcept {
    if (stage_ == Stage::Off)
        return;

    const float* left = sample_->channel(0);
    const float* right = sample_->channel(1);
    const std::int64_t numSampleFrames = sample_->numFrames;
    const std::int64_t last = numSampleFrames - 1;

    for (int i = 0; i < numFrames; ++i) {
        const auto index = static_cast<std::int64_t>(position_);
        if (index >= numSampleFrames) {
            kill();
            return;
        }

        switch (stage_) {
        case Stage::Attack:
            env_ += attackStep_;
            if (env_ >= 1.0f) {
                env_ = 1.0f;
                stage_ = Stage::Sustain;
            }
            break;
        case Stage::Release:
            env_ -= releaseStep_;
            if (env_ <= 0.0f) {
                kill();
                return;
            }
            break;
        default: break;
        }

        // Linear interpolation. TODO: higher-quality interpolation for large pitch shifts.
        const std::int64_t next = std::min(index + 1, last);
        const float frac = static_cast<float>(position_ - static_cast<double>(index));
        const float l = left[index] + frac * (left[next] - left[index]);
        const float r = right[index] + frac * (right[next] - right[index]);

        pressure_ += (pressureTarget_ - pressure_) * pressureCoeff_;
        const float gain = env_ * (1.0f - pressureAmount_ + pressureAmount_ * pressure_);

        outL[i] += l * gainL_ * gain;
        outR[i] += r * gainR_ * gain;
        position_ += increment_;
    }
}

} // namespace totem
