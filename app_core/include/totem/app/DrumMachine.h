#pragma once

#include "totem/app/HoldDetector.h"
#include "totem/app/PadParameters.h"
#include "totem/app/ScrapeTracker.h"
#include "totem/app/Screen.h"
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

#include <algorithm>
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
    FreePlay,  // plays only what is played on the pad. Played while recording, it is recorded
               // afresh: its notes are cleared and it goes back to Sequencer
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
        ScrapeTracker scrape; // how fast it moves along the strip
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
    float pedalLift = 0.0f;      // a finger on the pedal part of the strip lifting the foot: 0 = none .. 1 = at the top
    float scrape = 0.0f;         // a finger dragged along the strip: how much it scrapes, 0 = none
    float scrapePosition = 0.0f; // where, 0 = not sent yet
    bool fingerDown = false;     // a finger on the playing part of the strip: the hand is near the head
    std::chrono::steady_clock::time_point struckAt{};
};

// How the room is heard (see Room.h): a modelled head for headphones, or panned for speakers.
enum class Listening {
    Automatic,  // headphones when the output is headphones, else speakers
    Headphones,
    Speakers,
};

// The complete drum machine minus its screen: engine + audio + MIDI + front panel.
// Both apps create one of these and differ only in the ControlSurface and UI they attach.
//
// Not thread-safe: construct it and call every method from a single control/UI thread, and
// call update() regularly (every 1-2 ms on hardware; once per frame is fine in a GUI).
// The gain of the volume knob at `knob` (0..1): its cube, so the level falls evenly to the ear
// (half way is -18 dB, a tenth -60 dB) and 0 is silent.
inline float volumeGain(float knob) {
    const float k = std::clamp(knob, 0.0f, 1.0f);
    return k * k * k;
}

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

    // Samples. `name` is what the sample is called (default: its file name without .wav).
    bool loadSample(int pad, const std::filesystem::path& path, std::string& error, const std::string& name = {});
    void setPadSample(int pad, std::shared_ptr<const Sample> sample); // nullptr = none
    const Sample* padSample(int pad) const;
    // The WAV file the pad's sample was loaded from; empty if it wasn't loaded from a file.
    const std::filesystem::path& padSamplePath(int pad) const { return padSamplePaths_[static_cast<std::size_t>(pad)]; }
    // What the pad plays, by name: its instrument's, else its sample's, else "".
    std::string padSoundName(int pad) const;

    // Calculated instruments. A pad with a patch plays that instead of its sample; its recorded
    // notes stay. Edits can be heard at once, also while the instrument rings.
    const SynthPatch* padPatch(int pad) const; // nullptr = the pad plays its sample
    // The share of the strip, from the bottom, that is a pedal (an instrument with a Pedal node), 0 = none.
    // The foot rests on the pedal, holding it down; a finger there lifts it (the higher, the further), and
    // let go, it drops back. The rest of the strip plays the instrument as if it were all of it.
    float pedalZone(int pad) const;
    // An instrument that side motion shakes (a tambourine: one with Jingles). Its touch pad sends
    // all of its side motion, struck or not, and also while the spring brings it back.
    bool shakes(int pad) const;
    bool setPadPatch(int pad, SynthPatch patch, std::string& error); // false if a link isn't allowed
    void clearPadPatch(int pad);

    // Effects on a pad's sound (see Effects.h): up to kEffectSlots, each before or after the room.
    // setPadEffects() replaces them all (what is ringing in the old ones stops); a setting changed
    // with setPadEffectParam() is heard at once, without stopping anything.
    const PadEffects& padEffects(int pad) const { return effects_[static_cast<std::size_t>(pad)].settings; }
    void setPadEffects(int pad, const PadEffects& effects);
    void setPadEffectParam(int pad, int slot, int param, float value);

    // Pitch of a pad in semitones up or down, for samples and instruments. F3 + strip sets it.
    void setPadPitch(int pad, float semitones);
    float padPitch(int pad) const { return padSettings(pad).tuneSemitones; }
    bool settingPitch() const { return functionMode() == FunctionMode::Pitch; } // F3 is held

    // A pad's own settings (level, pan, pitch, ...), as last set.
    const PadSettings& padSettings(int pad) const { return padSettings_[static_cast<std::size_t>(pad)]; }
    // Any setting of a pad (see PadParameters.h), as 0..1 over its range.
    float parameterValue(int pad, const LevelTarget& target) const;
    void setParameterValue(int pad, const LevelTarget& target, float normalised);

    // The room the pads are heard in (see Room.h): its size and walls, the origin point and the
    // listener. Each pad stands in it by its own settings (PadParam::InRoom and RoomX/Y/Z, relative
    // to the origin point); a pad that isn't in the room is heard dry, with its Pan. At first every
    // pad stands in the room, in an arc in front of the listener.
    const RoomSettings& roomSettings() const { return room_; }
    void setRoomParam(RoomParam param, float value); // RoomParam::Headphones comes from setListening()
    Listening listening() const { return listening_; }
    void setListening(Listening listening);
    // How often each pad has sounded, and how hard the last time: for drawing the room.
    struct PadHit {
        std::uint32_t count = 0;
        float velocity = 0.0f;
    };
    const std::array<PadHit, kNumPads>& padHits() const { return padHits_; }

    // Function modes (F2, F3, F4, F5; see Screen.h). Turning one on turns the others off.
    FunctionMode functionMode() const;
    FunctionMode toggledMode() const { return mode_; } // the same, but ignoring F3
    void setFunctionMode(FunctionMode mode); // Main, PadControl, Edit or Sequence
    ScreenView screen() const;               // what the touch display shows
    // What the pad struck last is doing, for the main screen's picture (see InstrumentVisual). In
    // edit mode, the pad being edited, whatever is played.
    const InstrumentView& instrumentView() const { return instrumentView_; }
    bool padButtonLit(int pad) const;        // free play; in pad control and edit: what is chosen

    // Pad control (F2): a pad button chooses the pad; then the 8 pads play it, each with its own
    // value of one setting. The pitch: pads 1-8 go up the scale from the root note. Any other
    // setting: from its lowest (pad 1) to its highest (pad 8). Played notes keep their value
    // when recorded; the pad's own settings don't change.
    int controlledPad() const { return controlledPad_; } // -1 = none chosen yet
    void setControlledPad(int pad);
    int padControlScale() const { return padControlScale_; } // index in kScales
    void setPadControlScale(int scale);
    int padControlRoot() const { return padControlRoot_; } // semitones from C4, see Scales.h
    void setPadControlRoot(int semitones);
    // What pad control plays with on a pad. Kind::None = the pitch.
    const LevelTarget& padControlParameter(int pad) const { return levelTargets_[static_cast<std::size_t>(pad)]; }
    void setPadControlParameter(int pad, const LevelTarget& target);

    // Edit (F4): a pad button chooses the pad; the tabs on the touch display open its pages (see
    // parameterPages() and ScreenView::tabs). On a page, where a finger touches pad N sets setting N.
    int editPad() const { return editPad_; } // -1 = none chosen yet
    int editPage() const { return editPage_; }
    int editTabsFrom() const { return editTabsFrom_; } // the first tab in view, when they don't all fit
    void selectEditPad(int pad);
    void openEditPage(int page); // and scrolls the tabs so that its tab is in view
    void scrollEditTabs(int tabs); // + towards the last

    // A finger on the touch display, in screen pixels (see Screen.h). Returns false if there is
    // nothing there to touch.
    bool touchScreen(float x, float y);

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

    // The volume knob: the level of the main output, from silent (0) to full (1). The knob's
    // travel is turned into gain along an audio taper (volumeGain()).
    void setVolume(float knob);
    float volume() const { return volume_; }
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
    void padButton(int pad);
    int soundPad(int pad) const; // the pad a touch pad plays now
    int route(int pad) const;    // where what a touch pad does goes
    void playStrike(int pad, float velocity);
    void endStrike(int pad);
    void releaseAllPads();
    void editTouch(int pad);
    // Returns the finger that struck, if it has landed already.
    const TouchPadState::Touch* strikeLanded(int pad);
    bool onPedal(int pad, const TouchPadState::Touch& touch) const;
    void updateFingers(int pad);
    void updateRestingFingers();
    void publishPatches();
    void publishEffects();
    void handleEngineEvent(const EngineEvent& event);
    void updateLeds();
    void publishSong();
    void retireSongs();
    void sendRepeat(int pad);
    void updateListening();

    using SteadyClock = std::chrono::steady_clock;

    // The fastest finger on a pad's strip scrapes it.
    void updateScrape(int pad, SteadyClock::time_point now);

    hal::ControlSurface& surface_;
    Engine engine_;
    SampleBank bank_;
    platform::AudioDevice audio_;
    platform::MidiInput midi_;
    std::array<const Sample*, kNumPads> padSamples_{};
    std::array<std::filesystem::path, kNumPads> padSamplePaths_{};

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
    struct PadEffectChain {
        PadEffects settings{};
        std::unique_ptr<EffectChain> live;
        bool dirty = false;
    };
    struct RetiredEffects {
        std::unique_ptr<EffectChain> effects;
        std::uint64_t freeAfterBlock = 0;
    };
    std::array<PadEffectChain, kNumPads> effects_;
    std::vector<RetiredEffects> retiredEffects_;
    double effectsRate_ = 0.0; // the sample rate the live effects were made for
    std::chrono::steady_clock::time_point lastPatchPublish_{};
    std::array<PadSettings, kNumPads> padSettings_{};
    RoomSettings room_;
    Listening listening_ = Listening::Automatic;
    std::array<PadHit, kNumPads> padHits_{};
    InstrumentView instrumentView_;
    bool noteRepeat_ = false;
    bool settingPitch_ = false; // F3 is held

    FunctionMode mode_ = FunctionMode::Main; // never Pitch: that is F3 held
    int controlledPad_ = -1;
    int padControlScale_ = 0;
    int padControlRoot_ = 0;
    std::array<LevelTarget, kNumPads> levelTargets_{};
    std::array<float, kNumPads> levelSent_{}; // kLevelControl, as last sent to each pad
    int editPad_ = -1;
    int editPage_ = 0;
    int editTabsFrom_ = 0;
    // Per touch pad: whether its strike is sounding, and on which pad (pad control plays another).
    std::array<bool, kNumPads> sounding_{};
    std::array<int, kNumPads> routed_{};
    std::array<int, kNumPads> lastStriker_{}; // per pad: the touch pad that played it last
    std::vector<hal::ControlEvent> controlEvents_;
    std::array<TouchPadState, hal::kNumTouchPads> touchPads_{};
    std::uint32_t touchCount_ = 0;
    EventListener listener_;
    double tempo_ = 120.0; // set locally for the internal clock; followed from the engine when synced
    ClockSource clockSource_ = ClockSource::Internal;
    bool metronomeInPlayback_ = false;
    float volume_ = 1.0f;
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
