#pragma once

#include "totem/engine/Config.h"

#include <array>
#include <cstdint>
#include <iterator>

namespace totem {

// What a sequencer channel (or a live control) drives on an instrument.
// Every channel holds one value at a time, like a control voltage on a modular synth.
enum class ChannelKind : std::uint8_t {
    Gate,       // > 0 = on. Each on-point is a new note (a retrigger if the gate was already on)
    Pitch,      // MIDI note number; 60 = the sample's original pitch. 0 / no channel = 60
    Velocity,   // 0..1, read when a note starts
    Pressure,   // 0..1 aftertouch
    PitchWheel, // -1..+1
    Control,    // a numbered control change (see `control`), 0..1
};

inline constexpr float kDefaultPitch = 60.0f;

// A stereo buffer for each pad, for rendering every pad on its own (to put it through its effects
// and the room). Sounds are added to what is there.
struct PadOutputs {
    std::array<float*, kNumPads> left{};
    std::array<float*, kNumPads> right{};
};

// Control numbers for what the player does on a touch pad. 0 means "not set", except for
// kHandAmountControl. (72 is MIDI's release time; 16-19 are its general purpose controls.)
inline constexpr int kReleaseTimeControl = 72; // side motion: 0 left .. 0.5 centre .. 1 right
inline constexpr int kPositionControl = 16;    // striking finger: bottom .. top of the strip
inline constexpr int kSizeControl = 17;        // striking finger: contact size
inline constexpr int kHandPositionControl = 18; // fingers resting on the strip
inline constexpr int kHandAmountControl = 19;   // 0 = none
inline constexpr int kLevelControl = 20;        // pad control mode: value 0..1 of the pad's LevelTarget, 0 = none
inline constexpr int kPedalControl = 21;        // a finger on the pedal part of the strip lifting the foot: 0 = none .. 1 = all the way up
inline constexpr int kScrapeControl = 22;       // a pressed finger dragged along the strip: 0 = none .. 1 = fast and firm
inline constexpr int kScrapePositionControl = 23; // where that finger is
inline constexpr int kFingerDownControl = 24;     // 1 while a finger is on the playing part of the strip, 0 = none

inline constexpr int kPadControls[] = {kReleaseTimeControl, kPositionControl, kSizeControl, kHandPositionControl,
                                       kHandAmountControl, kLevelControl, kPedalControl, kScrapeControl,
                                       kScrapePositionControl, kFingerDownControl};
inline constexpr int kNumPadControls = static_cast<int>(std::size(kPadControls));

// Resting fingers (on the pedal too), scraping fingers and a finger staying down stay put between
// notes, as they need no strike; the other controls belong to a note.
constexpr bool isHandControl(int control) {
    return control == kHandPositionControl || control == kHandAmountControl || control == kPedalControl ||
           control == kScrapeControl || control == kScrapePositionControl || control == kFingerDownControl;
}

// Who played a note. Live notes and sequenced notes are released independently, so lifting a
// finger off a pad never cuts a note the sequencer is holding (and vice versa).
enum class NoteSource : std::uint8_t { Live, Sequencer };

// A sound source or processor in the shared rack. Instruments are independent of sequences:
// any number of sequences (and the live pads) can play the same instrument.
// Every method runs on the audio thread and must be real-time safe.
//
// An instrument has numbered *lanes*. A lane is one set of gate/pitch/velocity/pressure/...
// inputs: the sampler has one lane per pad; a synth would have one per voice channel.
class Instrument {
public:
    virtual ~Instrument() = default;

    virtual void prepare(double sampleRate) = 0;

    // Returns true if a sound was started.
    virtual bool noteOn(int lane, float pitch, float velocity, NoteSource source) noexcept = 0;
    virtual void noteOff(int lane, float pitch, NoteSource source) noexcept = 0;
    // Continuous values: Pressure, PitchWheel, Control.
    virtual void setValue(int lane, ChannelKind kind, int control, float value, NoteSource source) noexcept = 0;

    // Adds this instrument's output to outL/outR.
    virtual void render(float* outL, float* outR, int numFrames) noexcept = 0;

    virtual void fadeOutAll(int samples) noexcept = 0;
    virtual void killAll() noexcept = 0;
    virtual int activeVoiceCount() const noexcept = 0;
};

} // namespace totem
