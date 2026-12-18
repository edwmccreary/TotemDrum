#include "totem/app/DrumMachine.h"

#include "totem/app/ControlIds.h"
#include "totem/app/NoteRepeat.h"
#include "totem/engine/SampleLoader.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace totem::app {

namespace {
constexpr int kMidiFirstPadNote = 36; // C1: General MIDI kick; pads map to notes 36..43
constexpr auto kLedFlash = std::chrono::milliseconds(60);
constexpr auto kStrikeWindow = std::chrono::milliseconds(30); // a finger and its strike arrive this close together
constexpr auto kPatchInterval = std::chrono::milliseconds(10);
constexpr float kPositionStep = 0.003f; // ignore smaller finger movements
constexpr float kLightestHand = 0.35f;  // how much the lightest resting finger dampens
constexpr int kPitchRange = 12;         // semitones up and down on the strip
constexpr hal::Rgb kLedOff{0, 0, 0};
constexpr hal::Rgb kLedBeatColour{255, 255, 255};
constexpr hal::Rgb kLedPadColour{255, 64, 0};
constexpr hal::Rgb kLedPlayColour{0, 255, 0};
constexpr hal::Rgb kLedCountInColour{255, 160, 0};
constexpr hal::Rgb kLedRecordColour{255, 0, 0};
} // namespace

static_assert(hal::kNumTouchPads == kNumPads && hal::kNumPadButtons == kNumPads);

DrumMachine::DrumMachine(hal::ControlSurface& surface) : surface_(surface), bank_(engine_) {}

DrumMachine::~DrumMachine() {
    // Stop the threads that call into the engine before it is destroyed.
    midi_.close();
    audio_.close();
}

bool DrumMachine::startAudio(const platform::AudioDeviceConfig& config, std::string& error) {
    return audio_.open(config, *this, error);
}

void DrumMachine::stopAudio() { audio_.close(); }

bool DrumMachine::openMidiInput(const std::string& portHint, std::string& error) {
    return midi_.open(
        portHint, [this](const std::uint8_t* data, std::size_t size, std::int64_t ts) { handleMidi(data, size, ts); },
        error);
}

void DrumMachine::audioPrepare(double sampleRate, int /*bufferFrames*/) { engine_.prepare(sampleRate); }

void DrumMachine::audioRender(float* const* outputs, int numChannels, int numFrames) noexcept {
    engine_.process(outputs[0], outputs[1], numFrames);
    for (int c = 2; c < numChannels; ++c)
        std::fill_n(outputs[c], numFrames, 0.0f);
}

bool DrumMachine::send(const Command& command) {
    // The queue only fills if the audio thread is stalled; wait briefly rather than lose
    // a command, but never hang the UI if audio is stopped altogether.
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (engine_.pushCommand(CommandSource::Control, command))
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

void DrumMachine::update() {
    controlEvents_.clear();
    surface_.poll(controlEvents_);
    for (const auto& e : controlEvents_)
        handleControl(e);

    EngineEvent event;
    while (engine_.popEvent(event)) {
        handleEngineEvent(event);
        if (listener_)
            listener_(event);
    }

    updateRestingFingers();

    if (pauseHold_.poll(SteadyClock::now()))
        stopAllSounds();

    // While recording, the song changes constantly: send it at most every few milliseconds.
    if (songDirty_ && SteadyClock::now() - lastPublish_ >= kPublishInterval)
        publishSong();
    publishPatches();

    updateLeds();
    bank_.collectGarbage();
    retireSongs();
}

// --- Song ---------------------------------------------------------------------------------------

void DrumMachine::editSong(const std::function<void(Song&)>& edit) {
    edit(song_);
    songDirty_ = true;
}

void DrumMachine::publishSong() {
    auto compiled = compileSong(song_, liveSong_.get());
    if (!send(cmd::setSong(compiled.get())))
        return; // audio is not running; try again on a later update()
    songDirty_ = false;
    lastPublish_ = SteadyClock::now();
    // The engine stops using the old version once it has taken the new one.
    if (liveSong_)
        retiredSongs_.push_back({std::move(liveSong_), engine_.blocksProcessed() + 2});
    liveSong_ = std::move(compiled);
}

void DrumMachine::retireSongs() {
    const std::uint64_t now = engine_.blocksProcessed();
    std::erase_if(retiredSongs_, [now](const RetiredSong& r) { return now >= r.freeAfterBlock; });
    std::erase_if(retiredPrograms_, [now](const RetiredProgram& r) { return now >= r.freeAfterBlock; });
}

// --- Instruments --------------------------------------------------------------------------------

const SynthPatch* DrumMachine::padPatch(int pad) const {
    if (pad < 0 || pad >= kNumPads)
        return nullptr;
    const auto& patch = instruments_[static_cast<std::size_t>(pad)].patch;
    return patch ? &*patch : nullptr;
}

bool DrumMachine::setPadPatch(int pad, SynthPatch patch, std::string& error) {
    if (pad < 0 || pad >= kNumPads || compilePatch(patch, error) == nullptr)
        return false;
    auto& instrument = instruments_[static_cast<std::size_t>(pad)];
    instrument.patch = std::move(patch);
    instrument.dirty = true;
    return true;
}

void DrumMachine::clearPadPatch(int pad) {
    if (pad < 0 || pad >= kNumPads)
        return;
    auto& instrument = instruments_[static_cast<std::size_t>(pad)];
    instrument.patch.reset();
    instrument.dirty = true;
}

// A slider being dragged changes the patch constantly: send it at most every few milliseconds.
void DrumMachine::publishPatches() {
    const auto now = SteadyClock::now();
    if (now - lastPatchPublish_ < kPatchInterval)
        return;
    for (int pad = 0; pad < kNumPads; ++pad) {
        auto& instrument = instruments_[static_cast<std::size_t>(pad)];
        if (!instrument.dirty)
            continue;
        std::string error;
        auto program = instrument.patch ? compilePatch(*instrument.patch, error) : nullptr;
        if (!send(cmd::setPadProgram(pad, program.get())))
            return; // audio is not running; try again later
        instrument.dirty = false;
        lastPatchPublish_ = now;
        if (instrument.live)
            retiredPrograms_.push_back({std::move(instrument.live), engine_.blocksProcessed() + 2});
        instrument.live = std::move(program);
    }
}

void DrumMachine::setPadPitch(int pad, float semitones) {
    if (pad < 0 || pad >= kNumPads || padPitch(pad) == semitones)
        return;
    padPitch_[static_cast<std::size_t>(pad)] = semitones;
    send(cmd::setPadParam(pad, PadParam::Tune, semitones));
}

// --- Samples ------------------------------------------------------------------------------------

bool DrumMachine::loadSample(int pad, const std::filesystem::path& path, std::string& error) {
    auto sample = loadSampleFile(path, error);
    if (!sample)
        return false;
    setPadSample(pad, std::move(sample));
    return true;
}

void DrumMachine::setPadSample(int pad, std::shared_ptr<const Sample> sample) {
    if (pad < 0 || pad >= kNumPads)
        return;
    const Sample* raw = bank_.retain(std::move(sample));
    if (!send(cmd::assignSample(pad, raw))) {
        bank_.release(raw);
        return;
    }
    bank_.release(padSamples_[pad]); // safe: the engine has been told to stop using it
    padSamples_[pad] = raw;
}

const Sample* DrumMachine::padSample(int pad) const {
    return pad >= 0 && pad < kNumPads ? padSamples_[pad] : nullptr;
}

// --- Playing ------------------------------------------------------------------------------------

void DrumMachine::triggerPad(int pad, float velocity) { send(cmd::noteOn(pad, velocity)); }
void DrumMachine::releasePad(int pad) { send(cmd::noteOff(pad)); }
void DrumMachine::setPadPressure(int pad, float pressure) { send(cmd::padPressure(pad, pressure)); }
void DrumMachine::setPadMode(int pad, PadMode mode) {
    if (pad < 0 || pad >= kNumPads)
        return;
    touchPads_[static_cast<std::size_t>(pad)].mode = mode;
    send(cmd::padValue(CommandType::PadFreePlay, pad, mode == PadMode::FreePlay ? 1.0f : 0.0f));
}
void DrumMachine::setPadParam(int pad, PadParam param, float value) {
    if (param == PadParam::Tune)
        setPadPitch(pad, value);
    else
        send(cmd::setPadParam(pad, param, value));
}

// --- Transport ----------------------------------------------------------------------------------

void DrumMachine::play() { send(cmd::make(CommandType::Play)); }
void DrumMachine::togglePause() { send(cmd::make(CommandType::TogglePause)); }
void DrumMachine::toggleRecording() { send(cmd::make(CommandType::ToggleRecording)); }
void DrumMachine::stopAllSounds() { send(cmd::make(CommandType::StopAllSounds)); }

// A take is everything recorded between the playhead starting (or resuming) and it stopping.
// The song is saved when a take records its first note, so empty takes don't use up undo levels.
void DrumMachine::undo() {
    Song previous;
    if (!undo_.pop(previous))
        return;
    song_ = std::move(previous);
    songDirty_ = true;
    takeSaved_ = false; // anything recorded from here on is a new undo level
    publishSong();
}

void DrumMachine::jog(int steps) {
    // TODO: route to the value selected on screen once the UI has contexts. Tempo for now.
    setTempo(tempo_ + steps);
}

void DrumMachine::setTempo(double bpm) {
    tempo_ = std::clamp(bpm, kMinTempo, kMaxTempo);
    send(cmd::setTempo(tempo_));
}

void DrumMachine::setClockSource(ClockSource source) {
    clockSource_ = source;
    send(cmd::setClockSource(source));
}

void DrumMachine::setMetronomeInPlayback(bool enabled) {
    metronomeInPlayback_ = enabled;
    Command c = cmd::make(CommandType::SetMetronome);
    c.value = enabled ? 1.0f : 0.0f;
    send(c);
}

void DrumMachine::setMetronomeLevel(float level) {
    Command c = cmd::make(CommandType::SetMetronomeLevel);
    c.value = level;
    send(c);
}

// --- Input routing ------------------------------------------------------------------------------

// Runs on the MIDI driver thread: it may only touch the engine's MIDI command queue.
void DrumMachine::handleMidi(const std::uint8_t* data, std::size_t size, std::int64_t timestampNs) {
    const std::uint8_t status = data[0];
    Command c;
    bool valid = true;

    if (status >= 0xF8) { // system real-time
        switch (status) {
        case 0xF8: c = cmd::midiClockTick(timestampNs); break;
        case 0xFA: c = cmd::make(CommandType::MidiStart); break;
        case 0xFB: c = cmd::make(CommandType::MidiContinue); break;
        case 0xFC: c = cmd::make(CommandType::MidiStop); break;
        default: valid = false; break;
        }
    } else if (size >= 3) {
        const int pad = data[1] - kMidiFirstPadNote;
        const float value = data[2] / 127.0f;
        if (pad < 0 || pad >= kNumPads)
            return;
        switch (status & 0xF0) {
        case 0x90: c = data[2] > 0 ? cmd::noteOn(pad, value) : cmd::noteOff(pad); break;
        case 0x80: c = cmd::noteOff(pad); break;
        case 0xA0: c = cmd::padPressure(pad, value); break; // polyphonic aftertouch
        default: valid = false; break;
        }
    } else {
        valid = false;
    }

    if (valid)
        engine_.pushCommand(CommandSource::Midi, c);
}

void DrumMachine::handleControl(const hal::ControlEvent& e) {
    using hal::ControlType;
    switch (e.type) {
    case ControlType::PadStrike:
    case ControlType::PadPressure:
    case ControlType::PadRelease:
    case ControlType::PadSide:
    case ControlType::TouchDown:
    case ControlType::TouchMove:
    case ControlType::TouchUp: handleTouchPad(e); break;
    case ControlType::Button: {
        const bool down = e.value > 0.5f;
        if (const int pad = e.id - ids::kButtonPadBase; pad >= 0 && pad < hal::kNumPadButtons) {
            if (down)
                setPadMode(pad, touchPad(pad).mode == PadMode::Sequencer ? PadMode::FreePlay : PadMode::Sequencer);
            break;
        }
        switch (e.id) {
        case ids::kButtonPlay:
            if (down)
                play();
            break;
        case ids::kButtonPause:
            if (down) {
                togglePause();
                pauseHold_.press(SteadyClock::now());
            } else {
                pauseHold_.release();
            }
            break;
        case ids::kButtonRecord:
            if (down)
                toggleRecording();
            break;
        case ids::kButtonUndo:
            if (down)
                undo();
            break;
        case ids::kButtonRepeat:
            if (down)
                setNoteRepeat(!noteRepeat_);
            break;
        case ids::kButtonPitch: settingPitch_ = down; break;
        default: break;
        }
        break;
    }
    case ControlType::Encoder:
        if (e.id == ids::kEncoderJog)
            jog(static_cast<int>(e.value));
        break;
    case ControlType::Knob:
    case ControlType::Slider:
        // Assigned by the UI layer once the panel layout is defined.
        break;
    }
}

// Touch pads 1-8 play pads 1-8:
//   strike     plays the pad at once
//   side       left dampens the sound, right lets it ring out
//   strip      where the pad is struck, and other fingers resting there dampen it. With note
//              repeat on it sets the speed instead (NoteRepeat.h), and with F3 held the pitch.
void DrumMachine::handleTouchPad(const hal::ControlEvent& e) {
    using hal::ControlType;
    if (e.id >= touchPads_.size())
        return;
    TouchPadState& pad = touchPads_[e.id];
    switch (e.type) {
    case ControlType::PadStrike:
        pad.held = true;
        pad.velocity = e.value;
        sendSide(e.id, pad.side);
        strikeLanded(e.id);
        triggerPad(e.id, e.value);
        break;
    case ControlType::PadPressure:
        pad.pressure = e.value;
        setPadPressure(e.id, e.value);
        break;
    case ControlType::PadRelease:
        pad.held = false;
        pad.pressure = 0.0f;
        releasePad(e.id);
        sendSide(e.id, 0.0f); // ready for the next note; this one keeps the time it had
        break;
    case ControlType::PadSide:
        pad.side = e.value;
        if (pad.held) // not while the spring returns it to the centre
            sendSide(e.id, e.value);
        break;
    case ControlType::TouchDown:
    case ControlType::TouchMove:
    case ControlType::TouchUp: handleTouch(e); break;
    default: break;
    }
}

void DrumMachine::sendSide(int pad, float side) {
    send(cmd::padControl(pad, kReleaseTimeControl, 0.5f + 0.5f * side));
}

// The strike and the touch come from different sensors, in either order. A finger that lands
// together with a strike is the one that struck; all others are resting.
void DrumMachine::strikeLanded(int id) {
    TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
    const auto now = SteadyClock::now();
    TouchPadState::Touch* striking = nullptr;
    for (auto& t : pad.touches)
        if (t.down && !t.forPitch && now - t.landedAt < kStrikeWindow && (striking == nullptr || t.order > striking->order))
            striking = &t;
    if (striking != nullptr) {
        striking->landedAt = {}; // settled
        for (auto& t : pad.touches)
            if (t.down)
                t.resting = &t != striking;
    }
    // Already matched, or else the next finger to land within kStrikeWindow belongs to it.
    pad.struckAt = striking != nullptr ? SteadyClock::time_point{} : now;
    updateFingers(id);
}

void DrumMachine::updateRestingFingers() {
    const auto now = SteadyClock::now();
    for (int id = 0; id < hal::kNumTouchPads; ++id) {
        TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
        bool changed = false;
        for (auto& t : pad.touches)
            if (t.down && !t.resting && t.landedAt != SteadyClock::time_point{} && now - t.landedAt >= kStrikeWindow) {
                t.resting = true; // no strike came with it
                changed = true;
            }
        if (changed)
            updateFingers(id);
    }
}

void DrumMachine::handleTouch(const hal::ControlEvent& e) {
    TouchPadState& pad = touchPads_[e.id];
    if (e.touch >= pad.touches.size())
        return;
    auto& touch = pad.touches[e.touch];
    touch.down = e.type != hal::ControlType::TouchUp;
    touch.position = e.value;
    touch.size = e.size;
    if (e.type == hal::ControlType::TouchDown) {
        const auto now = SteadyClock::now();
        touch.order = ++touchCount_;
        touch.resting = false;
        touch.forPitch = settingPitch_;
        touch.landedAt = now;
        if (now - pad.struckAt < kStrikeWindow)
            strikeLanded(e.id); // the strike was first
    }
    if (touch.down && touch.forPitch && settingPitch_)
        setPadPitch(e.id, std::round((2.0f * touch.position - 1.0f) * kPitchRange));
    updateFingers(e.id);
}

// Sends what the fingers on a strip mean now.
void DrumMachine::updateFingers(int id) {
    TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
    const TouchPadState::Touch* latest = nullptr; // a finger that strikes goes before a resting one
    const TouchPadState::Touch* striking = nullptr;
    float handWeight = 0.0f;
    float handPosition = 0.0f;
    for (const auto& t : pad.touches) {
        if (!t.down || t.forPitch)
            continue;
        if (latest == nullptr || (latest->resting && !t.resting) || (latest->resting == t.resting && t.order > latest->order))
            latest = &t;
        if (t.resting) {
            const float weight = std::max(0.01f, t.size);
            handWeight += weight;
            handPosition += weight * t.position;
        } else if (striking == nullptr || t.order > striking->order) {
            striking = &t;
        }
    }
    pad.fingerPosition = latest != nullptr ? latest->position : -1.0f;
    sendRepeat(id);

    if (striking != nullptr && !noteRepeat_) {
        const float position = std::max(0.001f, striking->position);
        if (std::abs(position - pad.strikePosition) >= kPositionStep) {
            pad.strikePosition = position;
            send(cmd::padControl(id, kPositionControl, position));
        }
        if (std::abs(striking->size - pad.strikeSize) >= kPositionStep) {
            pad.strikeSize = striking->size;
            send(cmd::padControl(id, kSizeControl, striking->size));
        }
    }
    // While repeating, the finger that sets the speed is not a hand muting the drum.
    const bool muting = handWeight > 0.0f && !(noteRepeat_ && pad.held && latest != nullptr && latest->resting);
    const float amount = muting ? std::min(1.0f, kLightestHand + handWeight) : 0.0f;
    if (muting && std::abs(handPosition / handWeight - pad.handPosition) >= kPositionStep) {
        pad.handPosition = std::max(0.001f, handPosition / handWeight);
        send(cmd::padControl(id, kHandPositionControl, pad.handPosition));
    }
    if (amount != pad.handAmount && (amount == 0.0f || std::abs(amount - pad.handAmount) >= kPositionStep)) {
        pad.handAmount = amount;
        send(cmd::padControl(id, kHandAmountControl, amount));
    }
}

void DrumMachine::setNoteRepeat(bool on) {
    noteRepeat_ = on;
    for (int pad = 0; pad < kNumPads; ++pad)
        updateFingers(pad);
}

void DrumMachine::sendRepeat(int id) {
    TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
    const int repeat = noteRepeat_ && pad.fingerPosition >= 0.0f ? repeatTicksAt(pad.fingerPosition, pad.repeatTicks) : 0;
    if (repeat == pad.repeatTicks)
        return;
    pad.repeatTicks = repeat;
    send(cmd::padValue(CommandType::PadRepeat, id, static_cast<float>(repeat)));
}

void DrumMachine::handleEngineEvent(const EngineEvent& e) {
    const auto now = SteadyClock::now();
    switch (e.type) {
    case EventType::RecordNoteOn:
    case EventType::RecordNoteOff:
    case EventType::RecordPressure:
    case EventType::RecordControl: {
        Song before;
        const bool firstOfTake = !takeSaved_;
        if (firstOfTake)
            before = song_;
        if (recorder_.apply(song_, e)) {
            if (firstOfTake) {
                undo_.push(std::move(before));
                takeSaved_ = true;
            }
            songDirty_ = true;
        }
        break;
    }
    case EventType::Beat:
        surface_.setLed(ids::kLedBeat, kLedBeatColour);
        ledOffAt_[0] = now + kLedFlash;
        ledLit_[0] = true;
        break;
    case EventType::PadTriggered:
        if (e.pad < kNumPads) {
            surface_.setLed(static_cast<std::uint16_t>(ids::kLedPadBase + e.pad), kLedPadColour);
            ledOffAt_[e.pad + 1u] = now + kLedFlash;
            ledLit_[e.pad + 1u] = true;
        }
        break;
    case EventType::CountInBeat:
        // Play LED shows amber during count-in (green once playing); the beat LED flashes.
        surface_.setLed(ids::kLedPlay, kLedCountInColour);
        surface_.setLed(ids::kLedBeat, kLedBeatColour);
        ledOffAt_[0] = now + kLedFlash;
        ledLit_[0] = true;
        break;
    case EventType::TransportStateChanged: {
        const auto state = static_cast<TransportState>(static_cast<int>(e.value));
        if (lastState_ == TransportState::Stopped && state != TransportState::Stopped)
            takeSaved_ = false; // the playhead started or resumed: a new take begins
        lastState_ = state;
        surface_.setLed(ids::kLedPlay, static_cast<TransportState>(static_cast<int>(e.value)) == TransportState::Playing
                                           ? kLedPlayColour
                                           : kLedOff);
        break;
    }
    case EventType::RecordingChanged: surface_.setLed(ids::kLedRecord, e.value > 0.5f ? kLedRecordColour : kLedOff); break;
    case EventType::TempoChanged:
        if (clockSource_ == ClockSource::MidiExternal) // internal tempo is owned here, not echoed back
            tempo_ = e.value;
        break;
    }
}

void DrumMachine::updateLeds() {
    const auto now = SteadyClock::now();
    for (std::size_t i = 0; i < ledLit_.size(); ++i) {
        if (ledLit_[i] && now >= ledOffAt_[i]) {
            const auto id = i == 0 ? ids::kLedBeat : static_cast<std::uint16_t>(ids::kLedPadBase + i - 1);
            surface_.setLed(id, kLedOff);
            ledLit_[i] = false;
        }
    }
}

} // namespace totem::app
