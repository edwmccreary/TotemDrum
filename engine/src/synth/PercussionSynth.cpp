#include "totem/engine/synth/PercussionSynth.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {
constexpr double kTailSeconds = 0.002;
constexpr std::size_t index(int pad) { return static_cast<std::size_t>(pad); }
constexpr bool valid(int pad) { return pad >= 0 && pad < kNumPads; }
} // namespace

void PercussionSynth::prepare(double sampleRate) {
    sampleRate_ = sampleRate;
    for (Pad& p : pads_) {
        if (p.program != nullptr)
            p.program->prepare(sampleRate);
        p.lastL = p.lastR = p.tailL = p.tailR = 0.0f;
    }
}

void PercussionSynth::setProgram(int pad, SynthProgram* program) noexcept {
    if (!valid(pad))
        return;
    Pad& p = pads_[index(pad)];
    if (program != nullptr)
        program->prepare(sampleRate_);
    if (program != nullptr && p.program != nullptr) {
        program->adopt(*p.program);
    } else {
        p.tailL += p.lastL;
        p.tailR += p.lastR;
        p.lastL = p.lastR = 0.0f;
    }
    p.program = program;
}

void PercussionSynth::setPadParam(int pad, PadParam param, float value) noexcept {
    if (valid(pad))
        applyPadParam(pads_[index(pad)].settings, param, value);
}

void PercussionSynth::setFollowSequencer(int pad, bool follow) noexcept {
    if (valid(pad))
        pads_[index(pad)].followSequencer = follow;
}

void PercussionSynth::setForce(int pad, const float* force) noexcept {
    if (valid(pad))
        pads_[index(pad)].force = force;
}

void PercussionSynth::setLevelTarget(int pad, const LevelTarget& target) noexcept {
    if (valid(pad))
        pads_[index(pad)].levelTarget = target;
}

bool PercussionSynth::noteOn(int pad, float pitch, float velocity, NoteSource source) noexcept {
    if (!valid(pad) || !hasProgram(pad))
        return false;
    Pad& p = pads_[index(pad)];
    p.notePitch = pitch;
    p.lastStrike = source;
    p.program->strike(std::clamp(velocity, 0.0f, 1.0f));
    return true;
}

void PercussionSynth::setValue(int pad, ChannelKind kind, int control, float value, NoteSource source) noexcept {
    if (!valid(pad))
        return;
    PadControls& c = pads_[index(pad)].controls[static_cast<std::size_t>(source)];
    value = std::clamp(value, 0.0f, 1.0f);
    if (kind == ChannelKind::Pressure) {
        c.pressure = value;
        return;
    }
    if (kind != ChannelKind::Control)
        return;
    switch (control) { // 0 = not set
    case kReleaseTimeControl: {
        Pad& p = pads_[index(pad)];
        const float before = currentControls(p).side;
        c.side = value > 0.0f ? 2.0f * value - 1.0f : 0.0f;
        if (p.program != nullptr && currentControls(p).side != before)
            p.program->wake(); // it may shake a tambourine
        break;
    }
    case kHandAmountControl: c.handAmount = value; break;
    case kPositionControl:
        if (value > 0.0f)
            c.position = value;
        break;
    case kSizeControl:
        if (value > 0.0f)
            c.size = value;
        break;
    case kHandPositionControl:
        if (value > 0.0f)
            c.handPosition = value;
        break;
    case kLevelControl: c.level = value; break;
    case kScrapeControl: {
        Pad& p = pads_[index(pad)];
        c.scrape = value;
        if (p.program != nullptr && currentControls(p).scrape > 0.0f)
            p.program->wake(); // the scraping may make a sound of its own
        break;
    }
    case kFingerDownControl: c.fingerDown = value; break;
    case kScrapePositionControl:
        if (value > 0.0f)
            c.scrapePosition = value;
        break;
    case kPedalControl: {
        Pad& p = pads_[index(pad)];
        const float before = currentControls(p).pedalLift;
        c.pedalLift = value;
        if (p.program != nullptr && currentControls(p).pedalLift != before)
            p.program->wake(); // the cymbals may clap together
        break;
    }
    default: break;
    }
}

PadControls PercussionSynth::currentControls(const Pad& p) noexcept {
    const PadControls& live = p.controls[static_cast<std::size_t>(NoteSource::Live)];
    const PadControls& played = p.controls[static_cast<std::size_t>(NoteSource::Sequencer)];
    PadControls c = p.lastStrike == NoteSource::Live ? live : played;
    c.pressure = live.pressure;
    c.side = live.side;
    c.handAmount = live.handAmount;
    c.handPosition = live.handPosition;
    c.pedalLift = live.pedalLift;
    c.scrape = live.scrape;
    c.scrapePosition = live.scrapePosition;
    c.fingerDown = live.fingerDown;
    if (p.followSequencer) {
        c.fingerDown = std::max(c.fingerDown, played.fingerDown);
        if (played.scrape > c.scrape) {
            c.scrape = played.scrape;
            c.scrapePosition = played.scrapePosition;
        }
        c.pedalLift = std::max(c.pedalLift, played.pedalLift);
        c.pressure = std::max(c.pressure, played.pressure);
        if (std::abs(played.side) > std::abs(c.side))
            c.side = played.side;
        if (played.handAmount > c.handAmount) {
            c.handAmount = played.handAmount;
            c.handPosition = played.handPosition;
        }
    }
    return c;
}

void PercussionSynth::render(float* outL, float* outR, int numFrames) noexcept {
    PadOutputs out;
    out.left.fill(outL);
    out.right.fill(outR);
    render(out, numFrames);
}

void PercussionSynth::render(const PadOutputs& out, int numFrames) noexcept {
    constexpr int kChunk = 64;
    const auto slide = static_cast<float>(std::exp(-1.0 / (kTailSeconds * sampleRate_)));
    for (Pad& p : pads_) {
        if (p.program != nullptr)
            p.program->watch(&p - pads_.data() == watched_);
        const bool playing = p.program != nullptr && (p.program->active() || p.force != nullptr);
        const bool tail = std::abs(p.tailL) + std::abs(p.tailR) > 1e-6f;
        if (!playing && !tail)
            continue;
        SynthProgram::RenderParams params;
        params.controls = currentControls(p);
        PadSettings settings = p.settings;
        const LevelTarget& target = p.levelTarget;
        if (params.controls.level > 0.0f && target.kind == LevelTarget::Kind::Pad)
            applyPadParam(settings, target.padParam, padParamRange(target.padParam).toValue(params.controls.level));
        if (params.controls.level > 0.0f && target.kind == LevelTarget::Kind::Node) {
            params.overrideNode = target.node;
            params.overrideParam = target.param;
            params.overrideValue = params.controls.level;
        }
        params.semitones = settings.tuneSemitones + p.notePitch - kDefaultPitch;
        params.gain = settings.gain;
        params.pan = settings.pan;
        params.room = settings.inRoom; // centred: the room places it
        float* toL = out.left[static_cast<std::size_t>(&p - pads_.data())];
        float* toR = out.right[static_cast<std::size_t>(&p - pads_.data())];
        for (int done = 0; done < numFrames;) {
            const int frames = std::min(kChunk, numFrames - done);
            std::array<float, kChunk> l{};
            std::array<float, kChunk> r{};
            if (playing) {
                params.force = p.force != nullptr ? p.force + done : nullptr;
                p.program->render(params, l.data(), r.data(), frames);
                p.lastL = l[index(frames - 1)];
                p.lastR = r[index(frames - 1)];
            }
            for (int i = 0; i < frames; ++i) {
                toL[done + i] += l[index(i)] + p.tailL;
                toR[done + i] += r[index(i)] + p.tailR;
                p.tailL *= slide;
                p.tailR *= slide;
            }
            done += frames;
        }
        if (!tail)
            p.tailL = p.tailR = 0.0f;
    }
}

void PercussionSynth::fillView(InstrumentView& view) noexcept {
    view.synth = valid(watched_) && hasProgram(watched_);
    view.nodeCount = view.bodyCount = 0;
    view.jingles.id = 0;
    if (!view.synth)
        return;
    Pad& p = pads_[index(watched_)];
    view.semitones = p.settings.tuneSemitones + p.notePitch - kDefaultPitch;
    p.program->fillView(view);
}

void PercussionSynth::fadeOutAll(int samples) noexcept {
    for (Pad& p : pads_)
        if (p.program != nullptr)
            p.program->fadeOut(samples);
}

void PercussionSynth::killAll() noexcept {
    for (Pad& p : pads_) {
        if (p.program != nullptr)
            p.program->silence();
        p.lastL = p.lastR = p.tailL = p.tailR = 0.0f;
    }
}

int PercussionSynth::activeVoiceCount() const noexcept {
    return static_cast<int>(
        std::count_if(pads_.begin(), pads_.end(), [](const Pad& p) { return p.program != nullptr && p.program->active(); }));
}

} // namespace totem
