#pragma once

#include "totem/app/HoldDetector.h"
#include "totem/app/TakeRecorder.h"
#include "totem/app/UndoHistory.h"
#include "totem/engine/CompiledSong.h"
#include "totem/engine/Engine.h"
#include "totem/engine/SampleBank.h"
#include "totem/engine/synth/SynthPatch.h"
#include "totem/engine/synth/SynthProgram.h"
#include "totem/hal/ControlSurface.h"
#include "totem/hal/PanelLayout.h"
#include "totem/platform/AudioDevice.h"
#include "totem/platform/MidiInput.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace totem::app {

enum class PadMode {
    Sequencer, // plays the recorded notes, plus whatever is played on the pad
    FreePlay,  // plays only what is played on the pad; nothing is recorded
};

// What the player is doing on one of the 8 touch pads right now.
struct TouchPadState {
    struct Touch {
        bool down = false;
        float position = 0.0f; // 0 = bottom of the strip, 1 = top
        float size = 0.0f;     // contact size 0..1
        std::uint32_t order = 0; // counts up: the finger that landed last has the highest
        bool resting = false;    // lies on the strip without having struck the pad
        bool forPitch = false;   // landed while F3 was held: it sets the pitch and nothing else
        std::chrono::steady_clock::time_point landedAt{}; // until it is known which of the two it is
    };
    bool held = false;
    float velocity = 0.0f; // of the latest strike
    float pressure = 0.0f; // 0..1 while held
    float side = 0.0f;     // -1 = left, 0 = centre, 1 = right
    std::array<Touch, hal::kMaxTouchesPerPad> touches{};
    PadMode mode = PadMode::Sequencer;
    int repeatTicks = 0; // ticks between repeats while held, 0 = no repeat
    float fingerPosition = -1.0f; // the finger that sets the repeat speed, -1 = none
    float strikePosition = 0.0f;  // where the striking finger is or was last, 0 = not known yet
    float strikeSize = 0.0f;
    float handPosition = 0.0f;   // the resting fingers...
    float handAmount = 0.0f;     // ...and how firmly they lie there, 0 = none
    std::chrono::steady_clock::time_point struckAt{};
};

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

    // Calculated instruments. A pad with a patch plays that instead of its sample; its recorded
    // notes stay. Edits can be heard at once, also while the instrument rings.
    const SynthPatch* padPatch(int pad) const; // nullptr = the pad plays its sample
    bool setPadPatch(int pad, SynthPatch patch, std::string& error); // false if a link isn't allowed
    void clearPadPatch(int pad);

    // Pitch of a pad in semitones up or down, for samples and instruments. F3 + strip sets it.
    void setPadPitch(int pad, float semitones);
    float padPitch(int pad) const { return padPitch_[static_cast<std::size_t>(pad)]; }
    bool settingPitch() const { return settingPitch_; } // F3 is held

    // Note repeat: while on, a held pad repeats at a speed set by the finger. F1 toggles it.
    void setNoteRepeat(bool on);
    bool noteRepeat() const { return noteRepeat_; }

    // Playing
    void triggerPad(int pad, float velocity);
    void releasePad(int pad);
    void setPadPressure(int pad, float pressure);
    void setPadParam(int pad, PadParam param, float value);

    void setPadMode(int pad, PadMode mode); // the pad buttons toggle this

    // Live state of touch pad 0..7.
    const TouchPadState& touchPad(int pad) const { return touchPads_[static_cast<std::size_t>(pad)]; }

    // Transport (rules: see Engine). These are what the hardware buttons do.
    void play();            // start from the beginning
    void togglePause();     // pause / resume
    void toggleRecording();
    void undo();            // undo the last recording take (8 levels)
    void stopAllSounds();   // quick fade-out of everything that is ringing
    void jog(int steps);    // jog wheel: changes the value of the current context

    void setTempo(double bpm);
    void setClockSource(ClockSource source);
    void setMetronomeInPlayback(bool enabled);
    void setMetronomeLevel(float level);
    double tempo() const { return tempo_; }
    bool metronomeInPlayback() const { return metronomeInPlayback_; }

    TransportState transportState() const { return engine_.transportState(); }
    bool isRecording() const { return engine_.isRecording(); }
    std::int64_t songTick() const { return engine_.songTick(); }

    // The song. Edit it through editSong() so the engine gets the new version; edits made while
    // playing take effect immediately and playback carries on.
    const Song& song() const { return song_; }
    void editSong(const std::function<void(Song&)>& edit);
    std::size_t undoLevels() const { return undo_.size(); }
    double songPosition() const { return engine_.songPosition(); }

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
    void handleTouchPad(const hal::ControlEvent& event);
    void handleTouch(const hal::ControlEvent& event);
    void sendSide(int pad, float side);
    void strikeLanded(int pad);
    void updateFingers(int pad);
    void updateRestingFingers();
    void publishPatches();
    void handleEngineEvent(const EngineEvent& event);
    void updateLeds();
    void publishSong();
    void retireSongs();
    void sendRepeat(int pad);

    using SteadyClock = std::chrono::steady_clock;

    hal::ControlSurface& surface_;
    Engine engine_;
    SampleBank bank_;
    platform::AudioDevice audio_;
    platform::MidiInput midi_;
    std::array<const Sample*, kNumPads> padSamples_{};

    // Instruments: like the song, edited here, then compiled and handed to the audio thread.
    struct PadInstrument {
        std::optional<SynthPatch> patch;
        std::unique_ptr<SynthProgram> live;
        bool dirty = false;
    };
    struct RetiredProgram {
        std::unique_ptr<SynthProgram> program;
        std::uint64_t freeAfterBlock = 0;
    };
    std::array<PadInstrument, kNumPads> instruments_;
    std::vector<RetiredProgram> retiredPrograms_;
    std::chrono::steady_clock::time_point lastPatchPublish_{};
    std::array<float, kNumPads> padPitch_{};
    bool noteRepeat_ = false;
    bool settingPitch_ = false;
    std::vector<hal::ControlEvent> controlEvents_;
    std::array<TouchPadState, hal::kNumTouchPads> touchPads_{};
    std::uint32_t touchCount_ = 0;
    EventListener listener_;
    double tempo_ = 120.0; // set locally for the internal clock; followed from the engine when synced
    ClockSource clockSource_ = ClockSource::Internal;
    bool metronomeInPlayback_ = false;
    HoldDetector pauseHold_{std::chrono::seconds(1)};

    // Song: edited here, compiled and handed to the audio thread by publishSong().
    static constexpr std::size_t kUndoLevels = 8;
    static constexpr auto kPublishInterval = std::chrono::milliseconds(5);
    Song song_ = Song::makeDefault();
    bool songDirty_ = true;
    SteadyClock::time_point lastPublish_{};
    std::unique_ptr<CompiledSong> liveSong_; // the version the engine is playing (or about to)
    struct RetiredSong {
        std::unique_ptr<CompiledSong> song;
        std::uint64_t freeAfterBlock = 0;
    };
    std::vector<RetiredSong> retiredSongs_;
    TakeRecorder recorder_;
    UndoHistory<Song, kUndoLevels> undo_;
    bool takeSaved_ = false; // undo snapshot taken for the current take
    TransportState lastState_ = TransportState::Stopped;

    // LED flash timing: index 0 = beat LED, 1..kNumPads = pad LEDs.
    std::array<SteadyClock::time_point, kNumPads + 1> ledOffAt_{};
    std::array<bool, kNumPads + 1> ledLit_{};
};

} // namespace totem::app
