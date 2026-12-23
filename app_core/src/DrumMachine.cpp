#include "totem/app/DrumMachine.h"

#include "totem/app/ControlIds.h"
#include "totem/app/NoteRepeat.h"
#include "totem/app/Scales.h"
#include "totem/engine/SampleLoader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>

namespace totem::app {

namespace {
constexpr int kMidiFirstPadNote = 36; // C1: General MIDI kick; pads map to notes 36..43
constexpr auto kLedFlash = std::chrono::milliseconds(60);
constexpr auto kStrikeWindow = std::chrono::milliseconds(30); // a finger and its strike arrive this close together
constexpr auto kPatchInterval = std::chrono::milliseconds(10);
constexpr float kPositionStep = 0.003f; // ignore smaller finger movements
constexpr float kLeastLift = 0.001f;   // a finger at the bottom of a pedal: not quite no finger
constexpr float kLightestHand = 0.35f;  // how much the lightest resting finger dampens
constexpr float kScrapeStep = 0.01f;    // smaller changes of a scrape aren't sent
constexpr int kPitchRange = 12;         // semitones up and down on the strip
constexpr float kEditMargin = 0.08f;    // edit mode: the ends of the strip are the lowest and highest value
constexpr hal::Rgb kLedOff{0, 0, 0};
constexpr hal::Rgb kLedBeatColour{255, 255, 255};
constexpr hal::Rgb kLedPadColour{255, 64, 0};
constexpr hal::Rgb kLedPlayColour{0, 255, 0};
constexpr hal::Rgb kLedCountInColour{255, 160, 0};
constexpr hal::Rgb kLedRecordColour{255, 0, 0};
} // namespace

static_assert(hal::kNumTouchPads == kNumPads && hal::kNumPadButtons == kNumPads);

DrumMachine::DrumMachine(hal::ControlSurface& surface) : surface_(surface), bank_(engine_) {
    for (int pad = 0; pad < kNumPads; ++pad)
        routed_[static_cast<std::size_t>(pad)] = lastStriker_[static_cast<std::size_t>(pad)] = pad;

    // The room as RoomSettings has it, and every pad in it: an arc 2 m in front of the listener.
    for (int p = 0; p < kNumRoomParams; ++p)
        send(cmd::setRoomParam(static_cast<RoomParam>(p), roomParamValue(room_, static_cast<RoomParam>(p))));
    for (int pad = 0; pad < kNumPads; ++pad) {
        constexpr float kDegrees = 3.14159265f / 180.0f;
        const float angle = (-52.5f + 15.0f * static_cast<float>(pad)) * kDegrees;
        setPadParam(pad, PadParam::RoomX, room_.listener.x + 2.0f * std::sin(angle));
        setPadParam(pad, PadParam::RoomY, room_.listener.y + 2.0f * std::cos(angle));
        setPadParam(pad, PadParam::RoomZ, 0.9f);
        setPadParam(pad, PadParam::InRoom, 1.0f);
    }
}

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
    // Automatic output: move to headphones or a TV as they are plugged in and out.
    if (std::string error; audio_.follow(error)) {
        if (audio_.isOpen())
            std::printf("Audio: now playing on %s\n", audio_.deviceName().c_str());
        else
            std::fprintf(stderr, "Audio: %s (trying again)\n", error.c_str());
    }

    updateListening();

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
    engine_.readInstrumentView(instrumentView_);

    updateRestingFingers();
    // A finger that stops moving reports nothing: its scrape dies away here.
    for (int pad = 0; pad < kNumPads; ++pad)
        updateScrape(pad, SteadyClock::now());

    if (pauseHold_.poll(SteadyClock::now()))
        stopAllSounds();

    // While recording, the song changes constantly: send it at most every few milliseconds.
    if (songDirty_ && SteadyClock::now() - lastPublish_ >= kPublishInterval)
        publishSong();
    publishPatches();
    publishEffects();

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
    std::erase_if(retiredEffects_, [now](const RetiredEffects& r) { return now >= r.freeAfterBlock; });
}

// --- Instruments --------------------------------------------------------------------------------

const SynthPatch* DrumMachine::padPatch(int pad) const {
    if (pad < 0 || pad >= kNumPads)
        return nullptr;
    const auto& patch = instruments_[static_cast<std::size_t>(pad)].patch;
    return patch ? &*patch : nullptr;
}

float DrumMachine::pedalZone(int pad) const {
    const SynthPatch* patch = padPatch(pad);
    const PatchNode* pedal = patch != nullptr ? patch->findType(NodeType::Pedal) : nullptr;
    return pedal != nullptr ? patch->get(pedal->id, param::pedal::Zone) : 0.0f;
}

bool DrumMachine::shakes(int pad) const {
    const SynthPatch* patch = padPatch(pad);
    return patch != nullptr && patch->findType(NodeType::Jingles) != nullptr;
}

bool DrumMachine::onPedal(int pad, const TouchPadState::Touch& touch) const { return touch.position < pedalZone(pad); }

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

// --- Effects --------------------------------------------------------------------------------------

void DrumMachine::setPadEffects(int pad, const PadEffects& effects) {
    if (pad < 0 || pad >= kNumPads)
        return;
    PadEffectChain& chain = effects_[static_cast<std::size_t>(pad)];
    PadEffects kept = effects;
    for (EffectSettings& e : kept)
        for (int p = 0; p < kMaxEffectParams; ++p)
            e.params[static_cast<std::size_t>(p)] = clampEffectParam(e.type, p, e.params[static_cast<std::size_t>(p)]);
    if (kept == chain.settings)
        return;
    chain.settings = kept;
    chain.dirty = true;
}

void DrumMachine::setPadEffectParam(int pad, int slot, int param, float value) {
    if (pad < 0 || pad >= kNumPads || slot < 0 || slot >= kEffectSlots || param < 0 || param >= kMaxEffectParams)
        return;
    PadEffectChain& chain = effects_[static_cast<std::size_t>(pad)];
    EffectSettings& e = chain.settings[static_cast<std::size_t>(slot)];
    value = clampEffectParam(e.type, param, value);
    if (e.params[static_cast<std::size_t>(param)] == value)
        return;
    e.params[static_cast<std::size_t>(param)] = value;
    if (!chain.dirty) // else the new effects, about to be sent, have it already
        send(cmd::setPadEffectParam(pad, slot, param, value));
}

// Effects are made here, where allocating is allowed, for the engine's sample rate.
void DrumMachine::publishEffects() {
    const double rate = engine_.sampleRate();
    if (rate != effectsRate_) { // a new audio device: everything again, for its rate
        for (PadEffectChain& chain : effects_)
            chain.dirty = chain.dirty || chain.live != nullptr;
        effectsRate_ = rate;
    }
    for (int pad = 0; pad < kNumPads; ++pad) {
        PadEffectChain& chain = effects_[static_cast<std::size_t>(pad)];
        if (!chain.dirty)
            continue;
        auto made = makeEffectChain(chain.settings, rate);
        if (!send(cmd::setPadEffects(pad, made.get())))
            return; // audio is not running; try again later
        chain.dirty = false;
        if (chain.live)
            retiredEffects_.push_back({std::move(chain.live), engine_.blocksProcessed() + 2});
        chain.live = std::move(made);
    }
}

void DrumMachine::setPadPitch(int pad, float semitones) {
    if (pad < 0 || pad >= kNumPads || padPitch(pad) == semitones)
        return;
    applyPadParam(padSettings_[static_cast<std::size_t>(pad)], PadParam::Tune, semitones);
    send(cmd::setPadParam(pad, PadParam::Tune, padPitch(pad)));
}

float DrumMachine::parameterValue(int pad, const LevelTarget& target) const {
    if (pad < 0 || pad >= kNumPads)
        return 0.0f;
    if (target.kind == LevelTarget::Kind::Pad)
        return padParamRange(target.padParam).toNormalised(padParamValue(padSettings(pad), target.padParam));
    if (target.kind == LevelTarget::Kind::Node)
        if (const SynthPatch* patch = padPatch(pad))
            if (const PatchNode* node = patch->findNode(target.node); node != nullptr && target.param < kMaxNodeParams)
                return node->params[target.param];
    return 0.0f;
}

void DrumMachine::setParameterValue(int pad, const LevelTarget& target, float normalised) {
    if (pad < 0 || pad >= kNumPads)
        return;
    normalised = std::clamp(normalised, 0.0f, 1.0f);
    if (target.kind == LevelTarget::Kind::Pad) {
        float value = padParamRange(target.padParam).toValue(normalised);
        if (target.padParam == PadParam::Tune || target.padParam == PadParam::ChokeGroup)
            value = std::round(value);
        if (target.padParam == PadParam::PlayMode || target.padParam == PadParam::InRoom)
            value = normalised >= 0.5f ? 1.0f : 0.0f;
        if (target.padParam == PadParam::RoomX || target.padParam == PadParam::RoomY || target.padParam == PadParam::RoomZ)
            value = std::round(value * 20.0f) / 20.0f; // 5 cm steps
        setPadParam(pad, target.padParam, value);
        return;
    }
    auto& instrument = instruments_[static_cast<std::size_t>(pad)];
    if (target.kind != LevelTarget::Kind::Node || !instrument.patch || target.param >= kMaxNodeParams)
        return;
    // A setting can't break a link, so the patch needn't be checked again.
    if (PatchNode* node = instrument.patch->findNode(target.node); node != nullptr && node->params[target.param] != normalised) {
        node->params[target.param] = normalised;
        instrument.dirty = true;
    }
}

// --- Samples ------------------------------------------------------------------------------------

bool DrumMachine::loadSample(int pad, const std::filesystem::path& path, std::string& error, const std::string& name) {
    if (pad < 0 || pad >= kNumPads) {
        error = "no such pad";
        return false;
    }
    auto sample = loadSampleFile(path, error);
    if (!sample)
        return false;
    if (!name.empty())
        sample->name = name;
    setPadSample(pad, std::move(sample));
    padSamplePaths_[static_cast<std::size_t>(pad)] = path;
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
    padSamplePaths_[static_cast<std::size_t>(pad)].clear();
}

const Sample* DrumMachine::padSample(int pad) const {
    return pad >= 0 && pad < kNumPads ? padSamples_[pad] : nullptr;
}

std::string DrumMachine::padSoundName(int pad) const {
    if (const SynthPatch* patch = padPatch(pad))
        return patch->name;
    if (const Sample* sample = padSample(pad))
        return sample->name;
    return {};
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
    if (pad < 0 || pad >= kNumPads)
        return;
    if (param == PadParam::Tune) {
        setPadPitch(pad, value);
        return;
    }
    applyPadParam(padSettings_[static_cast<std::size_t>(pad)], param, value);
    send(cmd::setPadParam(pad, param, value));
}

// --- Function modes -----------------------------------------------------------------------------

FunctionMode DrumMachine::functionMode() const {
    if (settingPitch_ && (mode_ == FunctionMode::Main || mode_ == FunctionMode::Sequence))
        return FunctionMode::Pitch;
    return mode_;
}

void DrumMachine::setFunctionMode(FunctionMode mode) {
    if (mode == FunctionMode::Pitch || mode == mode_)
        return;
    releaseAllPads(); // what the pads play changes
    if (mode_ == FunctionMode::Edit && editPad_ >= 0)
        send(cmd::pinView(editPad_, false)); // the picture follows what is played again
    mode_ = mode;
    controlledPad_ = -1;
    editPad_ = -1;
    editPage_ = 0;
    editTabsFrom_ = 0;
}

void DrumMachine::setControlledPad(int pad) {
    if (pad < -1 || pad >= kNumPads || pad == controlledPad_)
        return;
    releaseAllPads();
    controlledPad_ = pad;
}

void DrumMachine::setPadControlScale(int scale) { padControlScale_ = std::clamp(scale, 0, kNumScales - 1); }
void DrumMachine::setPadControlRoot(int semitones) { padControlRoot_ = std::clamp(semitones, kLowestRoot, kHighestRoot); }

void DrumMachine::setPadControlParameter(int pad, const LevelTarget& target) {
    if (pad < 0 || pad >= kNumPads)
        return;
    LevelTarget t = target;
    if (t.kind == LevelTarget::Kind::Pad && t.padParam == PadParam::Tune)
        t = {}; // the pitch goes with the note itself
    levelTargets_[static_cast<std::size_t>(pad)] = t;
    send(cmd::setPadLevelTarget(pad, t));
}

void DrumMachine::selectEditPad(int pad) {
    if (pad < -1 || pad >= kNumPads || pad == editPad_)
        return;
    editPad_ = pad;
    editPage_ = 0;
    editTabsFrom_ = 0;
    if (mode_ == FunctionMode::Edit)
        send(cmd::pinView(std::max(pad, 0), pad >= 0)); // the picture shows the pad being edited
}

// --- Room ---------------------------------------------------------------------------------------

void DrumMachine::setRoomParam(RoomParam param, float value) {
    if (param == RoomParam::Headphones)
        return;
    applyRoomParam(room_, param, value);
    send(cmd::setRoomParam(param, roomParamValue(room_, param)));
}

void DrumMachine::setListening(Listening listening) {
    listening_ = listening;
    updateListening();
}

void DrumMachine::updateListening() {
    const bool headphones = listening_ == Listening::Automatic
                                ? audio_.isOpen() && audio_.outputKind() == platform::OutputKind::Headphones
                                : listening_ == Listening::Headphones;
    if (headphones == room_.headphones)
        return;
    room_.headphones = headphones;
    send(cmd::setRoomParam(RoomParam::Headphones, headphones ? 1.0f : 0.0f));
}

namespace {

// How many page tabs are in view at a time, out of `pages`.
int tabsInView(int pages) {
    constexpr int bar = kScreenWidth - kSplitX;
    if (pages * kTabWidth <= bar)
        return pages;
    return (bar - 2 * kTabArrowWidth) / kTabWidth;
}

} // namespace

void DrumMachine::openEditPage(int page) {
    if (editPad_ < 0)
        return;
    const int pages = static_cast<int>(parameterPages(padPatch(editPad_)).size());
    if (page < 0 || page >= pages)
        return;
    editPage_ = page;
    const int inView = tabsInView(pages);
    editTabsFrom_ = std::clamp(editTabsFrom_, std::max(0, page - inView + 1), page);
}

void DrumMachine::scrollEditTabs(int tabs) {
    if (editPad_ < 0)
        return;
    const int pages = static_cast<int>(parameterPages(padPatch(editPad_)).size());
    editTabsFrom_ = std::clamp(editTabsFrom_ + tabs, 0, pages - tabsInView(pages));
}

bool DrumMachine::touchScreen(float x, float y) {
    for (const ScreenView::Tab& tab : screen().tabs) {
        if (x < tab.x || x >= tab.x + tab.w || y < tab.y || y >= tab.y + tab.h)
            continue;
        if (!tab.enabled)
            return false;
        switch (tab.kind) {
        case ScreenView::Tab::Kind::Page: openEditPage(tab.page); break;
        case ScreenView::Tab::Kind::Back: scrollEditTabs(-1); break;
        case ScreenView::Tab::Kind::Forward: scrollEditTabs(1); break;
        }
        return true;
    }
    return false;
}

bool DrumMachine::padButtonLit(int pad) const {
    switch (mode_) {
    case FunctionMode::PadControl: return pad == controlledPad_;
    case FunctionMode::Edit: return pad == editPad_;
    default: return touchPad(pad).mode == PadMode::FreePlay;
    }
}

ScreenView DrumMachine::screen() const {
    ScreenView view;
    view.mode = functionMode();
    view.text = functionModeName(view.mode);
    switch (view.mode) {
    case FunctionMode::Main:
        view.instrument = true;
        view.room = true;
        break;
    case FunctionMode::PadControl:
        view.hint = controlledPad_ < 0 ? "press a pad button to choose a pad"
                                       : "pad " + std::to_string(controlledPad_ + 1);
        break;
    case FunctionMode::Edit: {
        view.instrument = true;
        if (editPad_ < 0) {
            view.hint = "press a pad button to choose a pad";
            break;
        }
        const auto pages = parameterPages(padPatch(editPad_));
        const int count = static_cast<int>(pages.size());
        const int open = std::min(editPage_, count - 1);
        const int inView = tabsInView(count);
        const int from = std::clamp(editTabsFrom_, 0, count - inView);
        using Tab = ScreenView::Tab;
        auto x = static_cast<float>(kSplitX);
        constexpr auto h = static_cast<float>(kTabBarHeight);
        if (inView < count)
            view.tabs.push_back({Tab::Kind::Back, -1, "<", x, 0.0f, kTabArrowWidth, h, false, from > 0});
        for (int i = from; i < from + inView; ++i) {
            view.tabs.push_back({Tab::Kind::Page, i, pages[static_cast<std::size_t>(i)].name, x + (inView < count ? kTabArrowWidth : 0.0f), 0.0f,
                                 kTabWidth, h, i == open, true});
            x += kTabWidth;
        }
        if (inView < count)
            view.tabs.push_back({Tab::Kind::Forward, -1, ">", static_cast<float>(kScreenWidth - kTabArrowWidth), 0.0f,
                                 kTabArrowWidth, h, false, from + inView < count});
        const auto& settings = pages[static_cast<std::size_t>(open)].settings;
        view.grid = true;
        for (std::size_t i = 0; i < settings.size() && i < view.cells.size(); ++i)
            view.cells[i] = {true, settings[i].name, parameterValue(editPad_, settings[i].target)};
        break;
    }
    default: break;
    }
    return view;
}

void DrumMachine::padButton(int pad) {
    switch (mode_) {
    case FunctionMode::PadControl: setControlledPad(pad); break;
    case FunctionMode::Edit: selectEditPad(pad); break;
    default: setPadMode(pad, touchPad(pad).mode == PadMode::Sequencer ? PadMode::FreePlay : PadMode::Sequencer); break;
    }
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

void DrumMachine::setVolume(float knob) {
    volume_ = std::clamp(knob, 0.0f, 1.0f);
    Command c = cmd::make(CommandType::SetMainVolume);
    c.value = volumeGain(volume_);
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
                padButton(pad);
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
        case ids::kButtonPadControl:
            if (down)
                setFunctionMode(mode_ == FunctionMode::PadControl ? FunctionMode::Main : FunctionMode::PadControl);
            break;
        case ids::kButtonEdit:
            if (down)
                setFunctionMode(mode_ == FunctionMode::Edit ? FunctionMode::Main : FunctionMode::Edit);
            break;
        case ids::kButtonSequence:
            if (down)
                setFunctionMode(mode_ == FunctionMode::Sequence ? FunctionMode::Main : FunctionMode::Sequence);
            break;
        default: break;
        }
        break;
    }
    case ControlType::Encoder:
        if (e.id == ids::kEncoderJog)
            jog(static_cast<int>(e.value));
        break;
    case ControlType::Knob:
        if (e.id == ids::kKnobVolume)
            setVolume(e.value);
        break;
    case ControlType::Slider:
        // Assigned by the UI layer once the panel layout is defined.
        break;
    }
}

// Touch pads 1-8 play pads 1-8:
//   strike     plays the pad at once
//   side       left dampens the sound, right lets it ring out. A tambourine (shakes()) is shaken
//              by it instead, struck or not.
//   strip      where the pad is struck, and other fingers resting there dampen it. With note
//              repeat on it sets the speed instead (NoteRepeat.h), and with F3 held the pitch.
//              An instrument with a pedal (a hi-hat) has it on the lowest part of the strip
//              (pedalZone): the foot rests on it, holding it down, a finger there lifts the foot,
//              and a strike with it plays nothing else.
void DrumMachine::handleTouchPad(const hal::ControlEvent& e) {
    using hal::ControlType;
    if (e.id >= touchPads_.size())
        return;
    TouchPadState& pad = touchPads_[e.id];
    switch (e.type) {
    case ControlType::PadStrike:
        pad.held = true;
        pad.velocity = e.value;
        if (mode_ == FunctionMode::Edit)
            break; // the pads set values
        routed_[e.id] = soundPad(e.id);
        if (const auto* striking = strikeLanded(e.id); striking != nullptr && onPedal(routed_[e.id], *striking))
            break; // the foot on the pedal: the pedal itself makes the sound
        lastStriker_[static_cast<std::size_t>(routed_[e.id])] = e.id;
        sounding_[e.id] = true;
        sendSide(routed_[e.id], pad.side);
        playStrike(e.id, e.value);
        break;
    case ControlType::PadPressure:
        pad.pressure = e.value;
        if (sounding_[e.id] && lastStriker_[static_cast<std::size_t>(routed_[e.id])] == e.id)
            setPadPressure(routed_[e.id], e.value);
        break;
    case ControlType::PadRelease:
        pad.held = false;
        pad.pressure = 0.0f;
        endStrike(e.id);
        break;
    case ControlType::PadSide:
        pad.side = e.value;
        if (mode_ != FunctionMode::Edit && shakes(route(e.id))) { // the hand holding the tambourine
            sendSide(route(e.id), e.value);
            break;
        }
        // Not while the spring returns it to the centre.
        if (pad.held && sounding_[e.id] && lastStriker_[static_cast<std::size_t>(routed_[e.id])] == e.id)
            sendSide(routed_[e.id], e.value);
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

int DrumMachine::soundPad(int pad) const {
    return mode_ == FunctionMode::PadControl && controlledPad_ >= 0 ? controlledPad_ : pad;
}

int DrumMachine::route(int pad) const {
    return sounding_[static_cast<std::size_t>(pad)] ? routed_[static_cast<std::size_t>(pad)] : soundPad(pad);
}

// In pad control mode touch pad N plays the chosen pad, with value N of the setting.
void DrumMachine::playStrike(int pad, float velocity) {
    const int target = routed_[static_cast<std::size_t>(pad)];
    const auto t = static_cast<std::size_t>(target);
    float pitch = kDefaultPitch;
    float level = 0.0f; // the pad's own value
    if (mode_ == FunctionMode::PadControl && controlledPad_ >= 0) {
        if (levelTargets_[t].kind == LevelTarget::Kind::None)
            pitch = kDefaultPitch + static_cast<float>(padControlRoot_ + kScales[padControlScale_].degree(pad)) -
                    padPitch(target); // the note's pitch is added to the pad's own
        else
            level = std::max(0.001f, static_cast<float>(pad) / static_cast<float>(kNumPads - 1));
    }
    if (level != levelSent_[t]) {
        levelSent_[t] = level;
        send(cmd::padControl(target, kLevelControl, level));
    }
    send(cmd::noteOn(target, velocity, pitch));
}

void DrumMachine::endStrike(int pad) {
    const auto p = static_cast<std::size_t>(pad);
    if (!sounding_[p])
        return;
    sounding_[p] = false;
    const int target = routed_[p];
    if (lastStriker_[static_cast<std::size_t>(target)] != pad)
        return; // another touch pad has played it since
    releasePad(target);
    sendSide(target, 0.0f); // ready for the next note; this one keeps the time it had
}

// Before what the pads play changes: nothing may stay held or resting on the old pads.
void DrumMachine::releaseAllPads() {
    for (int id = 0; id < kNumPads; ++id) {
        TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
        const int target = route(id);
        endStrike(id);
        if (pad.handAmount > 0.0f) {
            pad.handAmount = 0.0f;
            send(cmd::padControl(target, kHandAmountControl, 0.0f));
        }
        if (pad.pedalLift > 0.0f) { // the foot drops back
            pad.pedalLift = 0.0f;
            send(cmd::padControl(target, kPedalControl, 0.0f));
        }
        if (pad.scrape > 0.0f) {
            pad.scrape = 0.0f;
            send(cmd::padControl(target, kScrapeControl, 0.0f));
        }
        if (pad.fingerDown) { // the hand lifts
            pad.fingerDown = false;
            send(cmd::padControl(target, kFingerDownControl, 0.0f));
        }
        if (pad.repeatTicks != 0) {
            pad.repeatTicks = 0;
            send(cmd::padValue(CommandType::PadRepeat, target, 0.0f));
        }
        pad.strikePosition = pad.strikeSize = pad.handPosition = pad.scrapePosition = 0.0f; // send them again
    }
}

// Edit mode: where the finger that touched last lies sets the value of the setting.
void DrumMachine::editTouch(int id) {
    const TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
    const TouchPadState::Touch* latest = nullptr;
    for (const auto& t : pad.touches)
        if (t.down && (latest == nullptr || t.order > latest->order))
            latest = &t;
    if (latest == nullptr || editPad_ < 0)
        return;
    const auto pages = parameterPages(padPatch(editPad_));
    if (static_cast<std::size_t>(editPage_) >= pages.size())
        return;
    const auto& page = pages[static_cast<std::size_t>(editPage_)].settings;
    if (static_cast<std::size_t>(id) >= page.size())
        return;
    setParameterValue(editPad_, page[static_cast<std::size_t>(id)].target,
                      (latest->position - kEditMargin) / (1.0f - 2.0f * kEditMargin));
}

// The strike and the touch come from different sensors, in either order. A finger that lands
// together with a strike is the one that struck; all others are resting.
const TouchPadState::Touch* DrumMachine::strikeLanded(int id) {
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
    return striking;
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
    if (e.type == hal::ControlType::TouchMove)
        touch.scrape.move(e.value, SteadyClock::now());
    if (e.type == hal::ControlType::TouchDown) {
        const auto now = SteadyClock::now();
        touch.scrape.land(e.value, now);
        touch.order = ++touchCount_;
        touch.resting = false;
        touch.forPitch = settingPitch();
        touch.landedAt = now;
        if (now - pad.struckAt < kStrikeWindow && mode_ != FunctionMode::Edit)
            strikeLanded(e.id); // the strike was first
    }
    if (mode_ == FunctionMode::Edit) {
        editTouch(e.id);
        return;
    }
    if (touch.down && touch.forPitch && settingPitch())
        setPadPitch(e.id, std::round((2.0f * touch.position - 1.0f) * kPitchRange));
    updateFingers(e.id);
}

// Sends what the fingers on a strip mean now.
void DrumMachine::updateFingers(int id) {
    if (mode_ == FunctionMode::Edit)
        return; // the fingers set values instead
    TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
    const int target = route(id);
    const float zone = pedalZone(target);
    // Above a pedal, the rest of the strip is the whole instrument.
    auto played = [zone](const TouchPadState::Touch& t) { return (t.position - zone) / (1.0f - zone); };
    const TouchPadState::Touch* latest = nullptr; // a finger that strikes goes before a resting one
    const TouchPadState::Touch* striking = nullptr;
    const TouchPadState::Touch* pedal = nullptr;  // the latest on the pedal
    float handWeight = 0.0f;
    float handPosition = 0.0f;
    for (const auto& t : pad.touches) {
        if (!t.down || t.forPitch)
            continue;
        if (t.position < zone) {
            if (pedal == nullptr || t.order > pedal->order)
                pedal = &t;
            continue;
        }
        if (latest == nullptr || (latest->resting && !t.resting) || (latest->resting == t.resting && t.order > latest->order))
            latest = &t;
        if (t.resting) {
            const float weight = std::max(0.01f, t.size);
            handWeight += weight;
            handPosition += weight * played(t);
        } else if (striking == nullptr || t.order > striking->order) {
            striking = &t;
        }
    }
    pad.fingerPosition = latest != nullptr ? latest->position : -1.0f;
    sendRepeat(id);

    // Any finger on the strip above the pedal keeps the hand down near the head: a stick held there
    // bounces, and lies on the head when it settles. Not while repeating: then the finger only holds
    // the pad down.
    const bool down = latest != nullptr && !noteRepeat_;
    if (down != pad.fingerDown) {
        pad.fingerDown = down;
        send(cmd::padControl(target, kFingerDownControl, down ? 1.0f : 0.0f));
    }

    // Just above 0 at the bottom of the pedal part: 0 is no finger, and the foot falling back.
    const float lift = pedal != nullptr ? std::clamp(pedal->position / zone, kLeastLift, 1.0f) : 0.0f;
    if ((lift == 0.0f) != (pad.pedalLift == 0.0f) || std::abs(lift - pad.pedalLift) >= kPositionStep) {
        pad.pedalLift = lift;
        send(cmd::padControl(target, kPedalControl, lift));
    }

    if (striking != nullptr && !noteRepeat_) {
        const float position = std::max(0.001f, played(*striking));
        if (std::abs(position - pad.strikePosition) >= kPositionStep) {
            pad.strikePosition = position;
            send(cmd::padControl(target, kPositionControl, position));
        }
        if (std::abs(striking->size - pad.strikeSize) >= kPositionStep) {
            pad.strikeSize = striking->size;
            send(cmd::padControl(target, kSizeControl, striking->size));
        }
    }
    // While repeating, the finger that sets the speed is not a hand muting the drum.
    const bool muting = handWeight > 0.0f && !(noteRepeat_ && pad.held && latest != nullptr && latest->resting);
    const float amount = muting ? std::min(1.0f, kLightestHand + handWeight) : 0.0f;
    if (muting && std::abs(handPosition / handWeight - pad.handPosition) >= kPositionStep) {
        pad.handPosition = std::max(0.001f, handPosition / handWeight);
        send(cmd::padControl(target, kHandPositionControl, pad.handPosition));
    }
    if (amount != pad.handAmount && (amount == 0.0f || std::abs(amount - pad.handAmount) >= kPositionStep)) {
        pad.handAmount = amount;
        send(cmd::padControl(target, kHandAmountControl, amount));
    }
    updateScrape(id, SteadyClock::now());
}

// Any finger on the strip, striking or resting, that is dragged fast enough scrapes the pad; the
// fastest one counts. Not on the pedal, and not while note repeat is on: then a finger moving on
// the strip sets the repeat speed.
void DrumMachine::updateScrape(int id, SteadyClock::time_point now) {
    TouchPadState& pad = touchPads_[static_cast<std::size_t>(id)];
    const int target = route(id);
    const float zone = pedalZone(target);
    float amount = 0.0f;
    float position = 0.0f;
    if (mode_ != FunctionMode::Edit && !noteRepeat_)
        for (const auto& t : pad.touches) {
            if (!t.down || t.forPitch || t.position < zone)
                continue;
            if (const float a = ScrapeTracker::amount(t.scrape.speed(now), pad.pressure); a > amount) {
                amount = a;
                position = (t.position - zone) / (1.0f - zone); // above a pedal, the rest is the whole strip
            }
        }
    if (amount > 0.0f && std::abs(position - pad.scrapePosition) >= kPositionStep) {
        pad.scrapePosition = std::max(0.001f, position);
        send(cmd::padControl(target, kScrapePositionControl, pad.scrapePosition));
    }
    if (amount != pad.scrape && (amount == 0.0f || pad.scrape == 0.0f || std::abs(amount - pad.scrape) >= kScrapeStep)) {
        pad.scrape = amount;
        send(cmd::padControl(target, kScrapeControl, amount));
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
    send(cmd::padValue(CommandType::PadRepeat, route(id), static_cast<float>(repeat)));
}

void DrumMachine::handleEngineEvent(const EngineEvent& e) {
    const auto now = SteadyClock::now();
    switch (e.type) {
    case EventType::RecordNoteOn:
    case EventType::RecordNoteOff:
    case EventType::RecordPressure:
    case EventType::RecordControl:
    case EventType::RecordClearPad: {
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
            PadHit& hit = padHits_[e.pad];
            ++hit.count;
            hit.velocity = e.value;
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
    case EventType::PadFreePlayChanged:
        if (e.pad < kNumPads)
            touchPads_[e.pad].mode = e.value > 0.5f ? PadMode::FreePlay : PadMode::Sequencer;
        break;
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
