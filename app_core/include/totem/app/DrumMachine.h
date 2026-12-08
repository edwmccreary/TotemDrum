#pragma once

#include "totem/engine/Engine.h"
#include "totem/engine/SampleBank.h"
#include "totem/hal/ControlSurface.h"
#include "totem/platform/AudioDevice.h"
#include "totem/platform/MidiInput.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace totem::app {

// The complete drum machine minus its screen: engine + audio + MIDI + front panel.
// Both apps create one of these and differ only in the ControlSurface and UI they attach.
//
// Not thread-safe: construct it and call every method from a single control/UI thread, and
// call update() regularly (every 1-2 ms on hardware; once per frame is fine in a GUI).
class DrumMachine : private platform::AudioCallback {
public:
    using EventListener = std::function<void(const EngineEvent&)>;

    explicit DrumMachine(hal::ControlSurface& surface);
    ~DrumMachine() override;

    bool startAudio(const platform::AudioDeviceConfig& config, std::string& error);
    void stopAudio();
    bool openMidiInput(const std::string& portHint, std::string& error);

    // Polls the control surface, routes events, handles engine events, updates LEDs, frees samples.
    void update();

    // Samples
    bool loadSample(int pad, const std::filesystem::path& path, std::string& error);
    void setPadSample(int pad, std::shared_ptr<const Sample> sample);
    const Sample* padSample(int pad) const;

    // Playing
    void triggerPad(int pad, float velocity);
    void releasePad(int pad);
    void setPadPressure(int pad, float pressure);
    void setPadParam(int pad, PadParam param, float value);

    // Transport
    void setTempo(double bpm);
    void setClockSource(ClockSource source);
    void startTransport();
    void stopTransport();
    double tempo() const { return tempo_; }

    void setEventListener(EventListener listener) { listener_ = std::move(listener); }

    const platform::AudioDevice& audioDevice() const { return audio_; }
    const platform::MidiInput& midiInput() const { return midi_; }
    const Engine& engine() const { return engine_; }

private:
    void audioPrepare(double sampleRate, int bufferFrames) override;
    void audioRender(float* const* outputs, int numChannels, int numFrames) noexcept override;

    bool send(const Command& command);
    void handleMidi(const std::uint8_t* data, std::size_t size, std::int64_t timestampNs);
    void handleControl(const hal::ControlEvent& event);
    void handleEngineEvent(const EngineEvent& event);
    void updateLeds();

    using SteadyClock = std::chrono::steady_clock;

    hal::ControlSurface& surface_;
    Engine engine_;
    SampleBank bank_;
    platform::AudioDevice audio_;
    platform::MidiInput midi_;
    std::array<const Sample*, kNumPads> padSamples_{};
    std::vector<hal::ControlEvent> controlEvents_;
    EventListener listener_;
    double tempo_ = 120.0;

    // LED flash timing: index 0 = beat LED, 1..kNumPads = pad LEDs.
    std::array<SteadyClock::time_point, kNumPads + 1> ledOffAt_{};
    std::array<bool, kNumPads + 1> ledLit_{};
};

} // namespace totem::app
