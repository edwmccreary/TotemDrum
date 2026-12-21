#include "totem/engine/Sampler.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {
constexpr double kChokeSeconds = 0.005;
constexpr double kShortestReleaseSeconds = 0.02; // pad pushed fully to "damped"
} // namespace

void Sampler::prepare(double sampleRate) {
    sampleRate_ = sampleRate;
    killAll();
}

bool Sampler::noteOn(int pad, float pitch, float velocity, NoteSource source) noexcept {
    if (!valid(pad) || pads_[pad].sample == nullptr)
        return false;
    const Pad& p = pads_[pad];

    // Choke: a pad silences every other pad in the same group (e.g. closed hat chokes open hat).
    if (const int group = p.settings.chokeGroup; group != 0)
        for (auto& v : voices_)
            if (v.isActive() && v.pad() != pad && pads_[v.pad()].settings.chokeGroup == group)
                v.fadeOut(static_cast<int>(kChokeSeconds * sampleRate_));

    Voice::StartParams params;
    params.sample = p.sample;
    params.pad = pad;
    params.pitch = pitch;
    params.source = source;
    params.velocity = velocity;
    params.settings = p.settings;
    if (const float level = p.level[static_cast<std::size_t>(source)];
        level > 0.0f && p.levelTarget.kind == LevelTarget::Kind::Pad)
        applyPadParam(params.settings, p.levelTarget.padParam, padParamRange(p.levelTarget.padParam).toValue(level));
    params.outputSampleRate = sampleRate_;
    params.order = ++voiceOrder_;
    Voice& voice = allocateVoice();
    voice.start(params);
    applyReleaseTime(voice);
    return true;
}

void Sampler::noteOff(int pad, float pitch, NoteSource source) noexcept {
    if (!valid(pad) || pads_[pad].settings.playMode != PlayMode::Gate)
        return;
    for (auto& v : voices_)
        if (v.isActive() && v.pad() == pad && v.source() == source &&
            (source == NoteSource::Live || v.pitch() == pitch))
            v.release();
}

void Sampler::releasePad(int pad, NoteSource source) noexcept {
    for (auto& v : voices_)
        if (v.isActive() && v.pad() == pad && v.source() == source && pads_[pad].settings.playMode == PlayMode::Gate)
            v.release();
}

void Sampler::setReleaseTime(int pad, float value, NoteSource source) noexcept {
    const float now = value <= 0.0f ? 0.5f : std::min(value, 1.0f);
    pads_[pad].releaseTime[static_cast<std::size_t>(source)] = now;
    for (auto& v : voices_)
        if (v.isActive() && v.pad() == pad && v.source() == source && (!v.isReleasing() || now < 0.5f))
            applyReleaseTime(v);
}

void Sampler::applyReleaseTime(Voice& voice) const noexcept {
    if (!voice.isActive())
        return;
    const Pad& p = pads_[voice.pad()];
    if (p.settings.playMode != PlayMode::Gate)
        return;
    const double side = 2.0 * p.releaseTime[static_cast<std::size_t>(voice.source())] - 1.0; // -1 damped .. 1 rings
    const double own = p.settings.releaseMs * 0.001;
    auto stepFor = [this](double seconds) { return 1.0 / std::max(1.0, seconds * sampleRate_); };
    double release = stepFor(own);
    double damp = 0.0;
    if (side > 0.0) {
        release *= 1.0 - side; // at 1: no fade at all
    } else if (side < 0.0 && own > kShortestReleaseSeconds) {
        release = stepFor(own * std::pow(kShortestReleaseSeconds / own, -side));
        damp = release * -side;
    }
    if (voice.isReleasing()) // only ever make a ringing note shorter
        release = std::max(release, static_cast<double>(voice.releaseStep()));
    voice.setReleaseSteps(static_cast<float>(release), static_cast<float>(damp));
}

void Sampler::setValue(int pad, ChannelKind kind, int control, float value, NoteSource source) noexcept {
    if (!valid(pad))
        return;
    switch (kind) {
    case ChannelKind::Pressure:
        for (auto& v : voices_)
            if (v.isActive() && v.pad() == pad && v.source() == source)
                v.setPressure(value);
        break;
    case ChannelKind::Control:
        if (control == kReleaseTimeControl)
            setReleaseTime(pad, value, source);
        else if (control == kLevelControl)
            pads_[pad].level[static_cast<std::size_t>(source)] = std::clamp(value, 0.0f, 1.0f);
        break;
    default: break; // TODO: pitch wheel, and other control changes (e.g. mapped to pad parameters)
    }
}

void Sampler::render(float* outL, float* outR, int numFrames) noexcept {
    for (auto& v : voices_)
        if (v.isActive())
            v.render(outL, outR, numFrames);
}

void Sampler::render(const PadOutputs& out, int numFrames) noexcept {
    for (auto& v : voices_)
        if (v.isActive())
            v.render(out.left[static_cast<std::size_t>(v.pad())], out.right[static_cast<std::size_t>(v.pad())], numFrames);
}

void Sampler::fadeOutAll(int samples) noexcept {
    for (auto& v : voices_)
        v.fadeOut(samples);
}

void Sampler::killAll() noexcept {
    for (auto& v : voices_)
        v.kill();
}

int Sampler::activeVoiceCount() const noexcept {
    int active = 0;
    for (const auto& v : voices_)
        active += v.isActive() ? 1 : 0;
    return active;
}

void Sampler::assignSample(int pad, const Sample* sample) noexcept {
    if (!valid(pad))
        return;
    if (const Sample* old = pads_[pad].sample; old != nullptr)
        for (auto& v : voices_)
            if (v.sample() == old)
                v.kill();
    pads_[pad].sample = sample;
}

void Sampler::setPadParam(int pad, PadParam param, float value) noexcept {
    if (valid(pad))
        applyPadParam(pads_[pad].settings, param, value);
}

void Sampler::setLevelTarget(int pad, const LevelTarget& target) noexcept {
    if (valid(pad))
        pads_[pad].levelTarget = target;
}

Voice& Sampler::allocateVoice() noexcept {
    // Prefer a free voice, then the oldest releasing voice, then the oldest voice overall.
    Voice* oldestReleasing = nullptr;
    Voice* oldest = &voices_[0];
    for (auto& v : voices_) {
        if (!v.isActive())
            return v;
        if (v.isReleasing() && (oldestReleasing == nullptr || v.order() < oldestReleasing->order()))
            oldestReleasing = &v;
        if (v.order() < oldest->order())
            oldest = &v;
    }
    Voice& victim = oldestReleasing != nullptr ? *oldestReleasing : *oldest;
    victim.kill();
    return victim;
}

} // namespace totem
