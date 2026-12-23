#include "totem/engine/Engine.h"

#include "totem/engine/Denormals.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {
constexpr double kTwoPi = 6.28318530717958647692;

void fillClick(Sample& s, double sampleRate, double frequency) {
    constexpr double kSeconds = 0.03;
    s.name = "Metronome";
    s.sampleRate = static_cast<int>(sampleRate);
    s.numChannels = 1;
    s.numFrames = static_cast<std::int64_t>(kSeconds * sampleRate);
    s.data.resize(static_cast<std::size_t>(s.numFrames));
    for (std::int64_t i = 0; i < s.numFrames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        s.data[static_cast<std::size_t>(i)] = static_cast<float>(std::sin(kTwoPi * frequency * t) * std::exp(-t * 150.0));
    }
}
} // namespace

static_assert(kNumPads <= 32, "recordedHeld_ is a 32-bit mask");

Engine::Engine() {
    rack_[0] = &pads_;
    sequencer_.setOutput(this);
    clock_.prepare(sampleRate_);
    room_.prepare(sampleRate_);
    buildMetronomeClicks();
}

void Engine::prepare(double sampleRate) {
    sampleRate_ = sampleRate;
    preparedRate_.store(sampleRate, std::memory_order_relaxed);
    clock_.prepare(sampleRate);
    idleClock_.prepare(sampleRate);
    for (Instrument* instrument : rack_)
        if (instrument != nullptr)
            instrument->prepare(sampleRate);
    room_.prepare(sampleRate);
    metronomeVoice_.kill();
    buildMetronomeClicks();
}

void Engine::buildMetronomeClicks() {
    fillClick(clickAccent_, sampleRate_, 1600.0);
    fillClick(clickNormal_, sampleRate_, 1000.0);
}

bool Engine::pushCommand(CommandSource source, const Command& command) noexcept {
    return commands_[static_cast<std::size_t>(source)].tryPush(command);
}

bool Engine::popEvent(EngineEvent& event) noexcept { return events_.tryPop(event); }

void Engine::postEvent(EventType type, int pad, float value, std::int64_t position) noexcept {
    EngineEvent e;
    e.type = type;
    e.pad = static_cast<std::uint8_t>(pad);
    e.value = value;
    e.position = position;
    events_.tryPush(e); // dropped if the control thread has fallen behind; never block audio
}

void Engine::process(float* outL, float* outR, int numFrames, const float* const* padForces) noexcept {
    ScopedNoDenormals noDenormals;

    std::fill_n(outL, numFrames, 0.0f);
    std::fill_n(outR, numFrames, 0.0f);

    // Bring the sequencer up to now first, so live playing recorded below lands behind the playhead.
    if (sequencerPlaying())
        sequencer_.advanceTo(currentSongPosition());
    drainCommands();
    updateIdleClock();

    // Render in chunks that end on clock ticks and on sequencer events, so both are
    // sample-accurate (sequences can run at any speed, so their events fall between ticks).
    int done = 0;
    while (done < numFrames) {
        const bool sequencing = sequencerPlaying();
        if (sequencing)
            sequencer_.advanceTo(currentSongPosition());
        int chunk = std::min({numFrames - done, clock_.framesUntilNextTick(), idleClock_.framesUntilNextTick()});
        if (sequencing && chunk > 0) {
            const double frames = std::ceil(sequencer_.ticksUntilNextEvent() * clock_.samplesPerTick() - 1e-6);
            if (frames < static_cast<double>(chunk))
                chunk = std::max(1, static_cast<int>(frames));
        }
        if (chunk > 0) {
            for (int pad = 0; pad < kNumPads; ++pad)
                pads_.synth.setForce(pad, padForces != nullptr && padForces[pad] != nullptr ? padForces[pad] + done : nullptr);
            renderVoices(outL + done, outR + done, chunk);
            done += chunk;
            elapsedTicks_ += chunk / clock_.samplesPerTick();
        }
        if (idleClock_.advance(chunk))
            repeatHeldPads(idleTick_++);
        if (clock_.advance(chunk))
            onTick();
    }

    limit(outL, outR, numFrames);
    publishView(numFrames);

    int active = 0;
    for (const Instrument* instrument : rack_)
        if (instrument != nullptr)
            active += instrument->activeVoiceCount();
    activeVoices_.store(active, std::memory_order_relaxed);
    songTickOut_.store(songTick_, std::memory_order_relaxed);
    songPositionOut_.store(state_ == TransportState::Playing ? currentSongPosition() : sequencer_.songPosition(),
                           std::memory_order_relaxed);
    blocksProcessed_.fetch_add(1, std::memory_order_release);
}

void Engine::drainCommands() noexcept {
    Command c;
    for (auto& queue : commands_)
        while (queue.tryPop(c))
            handleCommand(c);
}

void Engine::handleCommand(const Command& c) noexcept {
    const bool padValid = c.pad < kNumPads;
    const bool external = clock_.source() == ClockSource::MidiExternal;
    switch (c.type) {
    case CommandType::NoteOn:
        if (padValid)
            liveNoteOn(c.pad, c.value, c.pitch);
        break;
    case CommandType::NoteOff:
        if (padValid)
            liveNoteOff(c.pad);
        break;
    case CommandType::PadPressure:
        if (padValid)
            livePressure(c.pad, c.value);
        break;
    case CommandType::PadControl:
        if (padValid)
            liveControl(c.pad, c.control, c.value);
        break;
    case CommandType::PadRepeat:
        if (padValid)
            livePads_[c.pad].repeatTicks = std::max(0, static_cast<int>(c.value));
        break;
    case CommandType::PadFreePlay:
        if (padValid)
            setFreePlay(c.pad, c.value >= 0.5f);
        break;

    // After these commands the audio thread holds no reference to the old sample or program, which
    // is what lets the control thread free it.
    case CommandType::AssignSample: pads_.sampler.assignSample(c.pad, c.sample); break;
    case CommandType::SetPadProgram: pads_.synth.setProgram(c.pad, c.program); break;
    case CommandType::SetPadEffects:
        if (padValid)
            padEffects_[c.pad] = c.effects;
        break;
    case CommandType::SetPadEffectParam:
        if (padValid && padEffects_[c.pad] != nullptr)
            padEffects_[c.pad]->setParam(c.slot, c.effectParam, c.value);
        break;
    case CommandType::SetPadParam:
        pads_.setPadParam(c.pad, c.param, c.value);
        room_.setPadParam(c.pad, c.param, c.value);
        break;
    case CommandType::SetRoomParam: room_.setParam(c.roomParam, c.value); break;
    case CommandType::PinView:
        viewPinned_ = c.value >= 0.5f && c.pad < kNumPads;
        if (viewPinned_) {
            viewPad_ = c.pad;
            pads_.synth.watch(c.pad);
        }
        break;
    case CommandType::SetPadLevelTarget: pads_.setLevelTarget(c.pad, c.target); break;
    case CommandType::SetSong: sequencer_.setSong(c.song); break;

    case CommandType::SetTempo:
        if (!external) {
            clock_.setTempo(c.value);
            lastReportedTempo_ = clock_.tempo();
            postEvent(EventType::TempoChanged, 0, static_cast<float>(clock_.tempo()));
        }
        break;

    case CommandType::SetClockSource: clock_.setSource(c.clockSource); break;

    case CommandType::Play: play(); break;
    case CommandType::TogglePause: togglePause(); break;
    case CommandType::ToggleRecording: setRecording(!recording_); break;
    case CommandType::SetMetronome: metronomeInPlayback_ = c.value >= 0.5f; break;
    case CommandType::SetMetronomeLevel: metronomeLevel_ = std::max(0.0f, c.value); break;
    case CommandType::SetMainVolume: mainVolumeTarget_ = std::clamp(c.value, 0.0f, 1.0f); break;

    case CommandType::MidiClockTick:
        if (external) {
            clock_.onMidiClockTick(c.timestampNs);
            if (std::abs(clock_.tempo() - lastReportedTempo_) >= 0.1) {
                lastReportedTempo_ = clock_.tempo();
                postEvent(EventType::TempoChanged, 0, static_cast<float>(clock_.tempo()));
            }
        }
        break;
    case CommandType::MidiStart:
        if (external) {
            if (state_ != TransportState::Stopped)
                stopPlayhead();
            rewind();
            startPlayhead(/*allowCountIn*/ false);
        }
        break;
    case CommandType::MidiStop:
        if (external && state_ != TransportState::Stopped)
            stopPlayhead();
        break;
    case CommandType::MidiContinue:
        if (external && state_ == TransportState::Stopped)
            startPlayhead(/*allowCountIn*/ false);
        break;

    case CommandType::StopAllSounds: {
        const int fade = static_cast<int>(kStopAllFadeSeconds * sampleRate_);
        for (Instrument* instrument : rack_)
            if (instrument != nullptr)
                instrument->fadeOutAll(fade);
        metronomeVoice_.fadeOut(fade);
        break;
    }
    case CommandType::AllNotesOff:
        for (Instrument* instrument : rack_)
            if (instrument != nullptr)
                instrument->killAll();
        metronomeVoice_.kill();
        room_.silence();
        break;
    }
}

// --- Transport ----------------------------------------------------------------------------------

void Engine::play() noexcept {
    // Restarting a moving playhead counts as stopping it, which ends recording.
    if (state_ != TransportState::Stopped)
        stopPlayhead();
    rewind();
    startPlayhead(/*allowCountIn*/ true);
}

void Engine::rewind() noexcept {
    songTick_ = 0;
    tickPos_ = 0.0;
    sequencer_.rewind();
}

void Engine::togglePause() noexcept {
    if (state_ == TransportState::Stopped)
        startPlayhead(/*allowCountIn*/ true); // resume from the paused position
    else
        stopPlayhead();
}

void Engine::stopPlayhead() noexcept {
    if (sequencerPlaying())
        sequencer_.advanceTo(currentSongPosition());
    closeRecordedNotes();
    setRecording(false);
    sequencer_.stop(); // releases sequenced notes; one-shot sounds keep ringing
    clock_.stop();
    setState(TransportState::Stopped);
}

void Engine::startPlayhead(bool allowCountIn) noexcept {
    if (allowCountIn && recording_) {
        countInTick_ = 0;
        setState(TransportState::CountIn);
    } else {
        setState(TransportState::Playing);
    }
    clock_.start(); // the first tick fires at the start of this block
}

void Engine::setState(TransportState state) noexcept {
    if (state == state_)
        return;
    state_ = state;
    updateFollowSequencer();
    transportStateOut_.store(state, std::memory_order_relaxed);
    postEvent(EventType::TransportStateChanged, 0, static_cast<float>(state));
}

void Engine::setRecording(bool recording) noexcept {
    if (recording == recording_)
        return;
    if (!recording)
        closeRecordedHands();
    recording_ = recording;
    recordingOut_.store(recording, std::memory_order_relaxed);
    postEvent(EventType::RecordingChanged, 0, recording ? 1.0f : 0.0f);
}

void Engine::playClick(bool accent) noexcept {
    Voice::StartParams p;
    p.sample = accent ? &clickAccent_ : &clickNormal_;
    p.velocity = 1.0f;
    p.settings.gain = metronomeLevel_;
    p.outputSampleRate = sampleRate_;
    metronomeVoice_.start(p);
}

void Engine::onTick() noexcept {
    if (state_ == TransportState::CountIn) {
        const std::int64_t countInLength = static_cast<std::int64_t>(beatsPerBar_) * kInternalPpqn;
        if (countInTick_ < countInLength) {
            if (countInTick_ % kInternalPpqn == 0) {
                const std::int64_t beat = countInTick_ / kInternalPpqn;
                playClick(beat == 0);
                postEvent(EventType::CountInBeat, 0, 0.0f, beat);
            }
            repeatHeldPads(countInTick_);
            ++countInTick_;
            return;
        }
        setState(TransportState::Playing); // count-in done: this tick is the first song tick
    }
    if (state_ != TransportState::Playing)
        return;

    tickPos_ = static_cast<double>(songTick_);
    if (!sequencer_.running())
        sequencer_.start(tickPos_);

    if (songTick_ % kInternalPpqn == 0) {
        const std::int64_t beat = songTick_ / kInternalPpqn;
        if (recording_ || metronomeInPlayback_)
            playClick(beat % beatsPerBar_ == 0);
        postEvent(EventType::Beat, 0, 0.0f, beat);
    }
    sequencer_.advanceTo(tickPos_); // so that a repeat recorded now lands behind the playhead
    repeatHeldPads(songTick_);
    ++songTick_;
}

// --- Live playing and recording ---------------------------------------------------------------

double Engine::currentSongPosition() const noexcept { return tickPos_ + clock_.tickPhase(); }

void Engine::liveNoteOn(int pad, float velocity, float pitch) noexcept {
    LivePad& p = livePads_[pad];
    if (p.held)
        endLiveNote(pad);
    p.held = true;
    p.velocity = velocity;
    p.pitch = pitch > 0.0f ? pitch : kDefaultPitch;
    p.struckAt = elapsedTicks_;
    playLiveNote(pad, velocity);
}

void Engine::liveNoteOff(int pad) noexcept {
    livePads_[pad].held = false;
    livePads_[pad].pressure = 0.0f;
    pads_.synth.setValue(pad, ChannelKind::Pressure, 0, 0.0f, NoteSource::Live); // a drum rings on
    endLiveNote(pad);
}

void Engine::playLiveNote(int pad, float velocity) noexcept {
    LivePad& p = livePads_[pad];
    watchPad(pad, velocity);
    if (pads_.noteOn(pad, p.pitch, velocity, NoteSource::Live))
        postEvent(EventType::PadTriggered, pad, velocity);
    // A pad in free play that is played while recording is recorded afresh, and from then on it
    // plays its new notes.
    if (recording_ && p.freePlay && sequencerPlaying() && postRecordEvent(EventType::RecordClearPad, pad, 0.0f)) {
        setFreePlay(pad, false);
        postEvent(EventType::PadFreePlayChanged, pad, 0.0f);
    }
    if (recording_ && !p.freePlay && sequencerPlaying() &&
        postRecordEvent(EventType::RecordNoteOn, pad, velocity, 0, p.pitch)) {
        recordedHeld_ |= 1u << pad;
        for (int i = 0; i < kNumPadControls; ++i)
            postRecordEvent(EventType::RecordControl, pad, p.controls[static_cast<std::size_t>(i)], kPadControls[i]);
        if (p.pressure > 0.0f)
            postRecordEvent(EventType::RecordPressure, pad, p.pressure);
    }
}

void Engine::endLiveNote(int pad) noexcept {
    pads_.noteOff(pad, livePads_[pad].pitch, NoteSource::Live);
    if (isRecorded(pad)) {
        recordedHeld_ &= ~(1u << pad);
        postRecordEvent(EventType::RecordNoteOff, pad, 0.0f);
    }
}

void Engine::livePressure(int pad, float pressure) noexcept {
    livePads_[pad].pressure = pressure;
    pads_.setValue(pad, ChannelKind::Pressure, 0, pressure, NoteSource::Live);
    if (recording_ && sequencerPlaying() && isRecorded(pad))
        postRecordEvent(EventType::RecordPressure, pad, pressure);
}

void Engine::liveControl(int pad, int control, float value) noexcept {
    const auto* known = std::find(std::begin(kPadControls), std::end(kPadControls), control);
    if (known == std::end(kPadControls))
        return;
    // 0 means "not set" to the sequencer, so the lowest value is just above it.
    const float lowest = control == kHandAmountControl || control == kLevelControl || control == kPedalControl ||
                                 control == kScrapeControl || control == kFingerDownControl
                             ? 0.0f
                         : control == kReleaseTimeControl                       ? 0.01f
                                                                                : 0.001f;
    value = std::clamp(value, lowest, 1.0f);
    LivePad& p = livePads_[pad];
    float& stored = p.controls[static_cast<std::size_t>(known - std::begin(kPadControls))];
    if (control == kReleaseTimeControl && value != stored && viewPad_ != pad && !viewPinned_ && pads_.synth.shaken(pad)) {
        viewPad_ = pad; // shaking a tambourine shows it, as a strike would
        pads_.synth.watch(pad);
    }
    stored = value;
    pads_.setValue(pad, ChannelKind::Control, control, value, NoteSource::Live);
    if (recording_ && sequencerPlaying() && (isHandControl(control) ? !p.freePlay : isRecorded(pad)))
        postRecordEvent(EventType::RecordControl, pad, value, control);
}

void Engine::setFreePlay(int pad, bool freePlay) noexcept {
    LivePad& p = livePads_[pad];
    if (p.freePlay == freePlay)
        return;
    p.freePlay = freePlay;
    updateFollowSequencer();
    if (!freePlay)
        return;
    pads_.sampler.releasePad(pad, NoteSource::Sequencer);
    if (isRecorded(pad)) {
        recordedHeld_ &= ~(1u << pad);
        postRecordEvent(EventType::RecordNoteOff, pad, 0.0f);
    }
}

void Engine::repeatHeldPads(std::int64_t gridTick) noexcept {
    for (int pad = 0; pad < kNumPads; ++pad) {
        LivePad& p = livePads_[pad];
        if (!p.held || p.repeatTicks <= 0 || gridTick % p.repeatTicks != 0 ||
            elapsedTicks_ - p.struckAt < 0.5 * p.repeatTicks)
            continue;
        endLiveNote(pad);
        playLiveNote(pad, p.velocity);
    }
}

// With the playhead stopped there is no song time to line repeats up with, so the first pad held
// starts a clock of its own.
void Engine::updateIdleClock() noexcept {
    const bool wanted = state_ == TransportState::Stopped &&
                        std::any_of(livePads_.begin(), livePads_.end(), [](const LivePad& p) { return p.held; });
    if (wanted)
        idleClock_.setTempo(clock_.tempo());
    if (wanted == idleClock_.isRunning())
        return;
    if (wanted) {
        idleTick_ = 0;
        idleClock_.start();
    } else {
        idleClock_.stop();
    }
}

// Notes still held when the playhead stops end there, so every recorded note gets its end.
void Engine::closeRecordedNotes() noexcept {
    for (int pad = 0; pad < kNumPads; ++pad)
        if ((recordedHeld_ & (1u << pad)) != 0)
            postRecordEvent(EventType::RecordNoteOff, pad, 0.0f);
    recordedHeld_ = 0;
}

// A hand (or pedal, or scrape) still down when recording ends is lifted there, or it would stay
// down for ever.
void Engine::closeRecordedHands() noexcept {
    if (!sequencerPlaying())
        return;
    for (const int control : {kHandAmountControl, kPedalControl, kScrapeControl, kFingerDownControl}) {
        const auto i = static_cast<std::size_t>(
            std::find(std::begin(kPadControls), std::end(kPadControls), control) - std::begin(kPadControls));
        for (int pad = 0; pad < kNumPads; ++pad)
            if (const LivePad& p = livePads_[pad]; !p.freePlay && p.controls[i] > 0.0f)
                postRecordEvent(EventType::RecordControl, pad, 0.0f, control);
    }
}

// What the sequencer last did with a pad's hand, side and pressure only counts while it plays.
void Engine::updateFollowSequencer() noexcept {
    for (int pad = 0; pad < kNumPads; ++pad)
        pads_.synth.setFollowSequencer(pad, state_ == TransportState::Playing && !livePads_[pad].freePlay);
}

bool Engine::postRecordEvent(EventType type, int pad, float value, int control, float pitch) noexcept {
    Sequencer::RecordPosition where;
    if (!sequencer_.recordPosition(where))
        return false;
    EngineEvent e;
    e.type = type;
    e.pad = static_cast<std::uint8_t>(pad);
    e.control = static_cast<std::uint8_t>(control);
    e.value = value;
    e.pitch = pitch;
    e.position = where.tick;
    e.id = where.sequenceId;
    e.reverse = where.reverse;
    return events_.tryPush(e);
}

// --- Sequencer output ---------------------------------------------------------------------------

void Engine::sequencerNoteOn(int instrument, int lane, float pitch, float velocity) noexcept {
    if (instrument < 0 || instrument >= kMaxInstruments || rack_[instrument] == nullptr)
        return;
    if (instrument == 0 && lane >= 0 && lane < kNumPads && livePads_[lane].freePlay)
        return;
    if (instrument == 0)
        watchPad(lane, velocity);
    if (rack_[instrument]->noteOn(lane, pitch, velocity, NoteSource::Sequencer) && instrument == 0)
        postEvent(EventType::PadTriggered, lane, velocity);
}

void Engine::sequencerNoteOff(int instrument, int lane, float pitch) noexcept {
    if (instrument >= 0 && instrument < kMaxInstruments && rack_[instrument] != nullptr)
        rack_[instrument]->noteOff(lane, pitch, NoteSource::Sequencer);
}

void Engine::sequencerValue(int instrument, int lane, ChannelKind kind, int control, float value) noexcept {
    if (instrument >= 0 && instrument < kMaxInstruments && rack_[instrument] != nullptr)
        rack_[instrument]->setValue(lane, kind, control, value, NoteSource::Sequencer);
}

// Many sounds at once (e.g. a fast note repeat that rings out) can add up to more than full scale,
// which would distort harshly. This turns the output down just enough, and leaves it untouched
// the rest of the time.
void Engine::limit(float* outL, float* outR, int numFrames) noexcept {
    const auto recovery = static_cast<float>(1.0 / (kLimiterRecoverySeconds * sampleRate_));
    for (int i = 0; i < numFrames; ++i) {
        const float peak = std::max(std::abs(outL[i]), std::abs(outR[i]));
        limiterGain_ = std::min(1.0f, limiterGain_ + recovery);
        if (peak * limiterGain_ > 1.0f)
            limiterGain_ = 1.0f / peak;
        outL[i] *= limiterGain_;
        outR[i] *= limiterGain_;
    }
    // The main volume, after the limiter so turning it down never changes how the mix is limited.
    // A straight glide over the block, so turning the knob doesn't crackle.
    const float step = (mainVolumeTarget_ - mainVolume_) / static_cast<float>(std::max(1, numFrames));
    for (int i = 0; i < numFrames; ++i) {
        mainVolume_ += step;
        outL[i] *= mainVolume_;
        outR[i] *= mainVolume_;
    }
    mainVolume_ = mainVolumeTarget_;
}

void Engine::watchPad(int pad, float velocity) noexcept {
    if (viewPinned_ && pad != viewPad_)
        return;
    viewPad_ = pad;
    viewVelocity_ = velocity;
    ++viewHits_;
    pads_.synth.watch(pad);
}

void Engine::publishView(int numFrames) noexcept {
    viewFrames_ += numFrames;
    if (viewFrames_ < kViewSeconds * sampleRate_)
        return;
    viewFrames_ = 0;
    InstrumentView& view = view_.back();
    view.pad = viewPad_;
    view.hits = viewHits_;
    view.velocity = viewVelocity_;
    pads_.synth.fillView(view);
    view_.publish();
}

void Engine::renderVoices(float* outL, float* outR, int numFrames) noexcept {
    // Each pad on its own, in blocks the room can take: its effects before the room, the room
    // (or straight to the mix, if it is dry), then its effects after the room.
    const EffectContext context{clock_.samplesPerTick() * kInternalPpqn};
    for (int done = 0; done < numFrames;) {
        const int frames = std::min(Room::kMaxBlock, numFrames - done);
        float* toL = outL + done;
        float* toR = outR + done;
        PadOutputs own;
        for (std::size_t pad = 0; pad < kNumPads; ++pad) {
            std::fill_n(padLeft_[pad].data(), frames, 0.0f);
            std::fill_n(padRight_[pad].data(), frames, 0.0f);
            own.left[pad] = padLeft_[pad].data();
            own.right[pad] = padRight_[pad].data();
        }
        room_.clear(frames);
        pads_.render(own, frames);

        std::array<float*, kNumPads> afterL{}, afterR{}; // pads in the room with effects after it
        for (std::size_t pad = 0; pad < kNumPads; ++pad) {
            float* l = own.left[pad];
            float* r = own.right[pad];
            EffectChain* effects = padEffects_[pad];
            if (effects != nullptr)
                effects->process(EffectPlace::BeforeRoom, l, r, frames, context);
            if (float* bus = room_.bus(static_cast<int>(pad))) {
                for (int i = 0; i < frames; ++i)
                    bus[i] += l[i] + r[i];
                if (effects != nullptr && effects->has(EffectPlace::AfterRoom)) {
                    std::fill_n(l, frames, 0.0f); // the room's sound of it comes back here
                    std::fill_n(r, frames, 0.0f);
                    afterL[pad] = l;
                    afterR[pad] = r;
                }
                continue;
            }
            if (effects != nullptr)
                effects->process(EffectPlace::AfterRoom, l, r, frames, context);
            for (int i = 0; i < frames; ++i) {
                toL[i] += l[i];
                toR[i] += r[i];
            }
        }
        room_.process(toL, toR, frames, afterL.data(), afterR.data());
        for (std::size_t pad = 0; pad < kNumPads; ++pad) {
            if (afterL[pad] == nullptr)
                continue;
            padEffects_[pad]->process(EffectPlace::AfterRoom, afterL[pad], afterR[pad], frames, context);
            for (int i = 0; i < frames; ++i) {
                toL[i] += afterL[pad][i];
                toR[i] += afterR[pad][i];
            }
        }
        done += frames;
    }
    for (Instrument* instrument : rack_)
        if (instrument != nullptr && instrument != &pads_)
            instrument->render(outL, outR, numFrames);
    if (metronomeVoice_.isActive())
        metronomeVoice_.render(outL, outR, numFrames);
}

} // namespace totem
