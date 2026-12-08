#include "totem/app/DrumMachine.h"

#include "totem/app/ControlIds.h"
#include "totem/engine/SampleLoader.h"

#include <algorithm>
#include <thread>

namespace totem::app {

namespace {
constexpr int kMidiFirstPadNote = 36; // C1: General MIDI kick; pads map to notes 36..51
constexpr auto kLedFlash = std::chrono::milliseconds(60);
constexpr hal::Rgb kLedOff{0, 0, 0};
constexpr hal::Rgb kLedBeatColour{255, 255, 255};
constexpr hal::Rgb kLedPadColour{255, 64, 0};
} // namespace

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

    updateLeds();
    bank_.collectGarbage();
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
void DrumMachine::setPadParam(int pad, PadParam param, float value) { send(cmd::setPadParam(pad, param, value)); }

// --- Transport ----------------------------------------------------------------------------------

void DrumMachine::setTempo(double bpm) { send(cmd::setTempo(bpm)); }
void DrumMachine::setClockSource(ClockSource source) { send(cmd::setClockSource(source)); }
void DrumMachine::startTransport() { send(cmd::make(CommandType::TransportStart)); }
void DrumMachine::stopTransport() { send(cmd::make(CommandType::TransportStop)); }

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
    case ControlType::PadStrike: triggerPad(e.id, e.value); break;
    case ControlType::PadPressure: setPadPressure(e.id, e.value); break;
    case ControlType::PadRelease: releasePad(e.id); break;
    case ControlType::Button:
        if (e.value > 0.5f) {
            if (e.id == ids::kButtonPlay)
                startTransport();
            else if (e.id == ids::kButtonStop)
                stopTransport();
        }
        break;
    case ControlType::Encoder:
    case ControlType::Knob:
    case ControlType::Slider:
        // Assigned by the UI layer once the panel layout is defined.
        break;
    }
}

void DrumMachine::handleEngineEvent(const EngineEvent& e) {
    const auto now = SteadyClock::now();
    switch (e.type) {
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
    case EventType::TempoChanged: tempo_ = e.value; break;
    case EventType::TransportStarted:
    case EventType::TransportStopped: break;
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
