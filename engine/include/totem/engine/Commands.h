#pragma once

#include "totem/engine/Clock.h"
#include "totem/engine/Instrument.h"
#include "totem/engine/PadSettings.h"
#include "totem/engine/Room.h"

#include <cstdint>

namespace totem {
class EffectChain;
}

namespace totem {

struct Sample;
struct CompiledSong;
class SynthProgram;

// Messages sent *to* the audio thread. Plain data so they can travel through an SpscQueue.
enum class CommandType : std::uint8_t {
    NoteOn,       // pad, value = velocity 0..1, pitch (kDefaultPitch = the pad's own)
    NoteOff,      // pad
    PadPressure,  // pad, value = pressure 0..1 (continuous, from the pressure-sensitive pad)
    PadControl,   // pad, control = one of kPadControls, value 0..1 (see Instrument.h)
    PadRepeat,      // pad, value = ticks between repeats while the pad is held, 0 = off
    PadFreePlay,    // pad, value: 1 = the pad ignores the sequencer and isn't recorded
    AssignSample, // pad, sample (may be nullptr to clear)
    SetPadProgram, // pad, program: play this instead of the sample (nullptr = the sample again)
    SetPadEffects, // pad, effects: the pad's effects from now on (nullptr = none); the old ones aren't used after this
    SetPadEffectParam, // pad, slot, effectParam, value: a setting of one of the pad's effects (see Effects.h)
    SetPadParam,  // pad, param, value
    SetPadLevelTarget, // pad, target: what kLevelControl changes on that pad
    SetRoomParam, // roomParam, value (see Room.h)
    PinView,      // pad, value: 1 = the instrument picture shows this pad, whatever is played; 0 = the pad struck last again
    SetTempo,     // value = BPM (internal clock)
    SetClockSource,
    SetSong,      // song (the audio thread plays it from now on; the sender retires the old one)

    // Transport (see Engine for the exact rules)
    Play,            // start the playhead from the beginning
    TogglePause,     // pause / resume from the current position
    ToggleRecording, // arm/disarm (stopped) or punch in/out (playing)
    SetMetronome,    // value: 1 = click during normal playback too (always clicks when recording)
    SetMetronomeLevel, // value: linear gain
    SetMainVolume,     // value: linear gain of the main output, 0..1 (after the limiter)

    MidiClockTick, // timestampNs = host time the 0xF8 byte arrived
    MidiStart,
    MidiStop,
    MidiContinue,

    StopAllSounds, // quick fade-out of every voice
    AllNotesOff,   // immediate cut of every voice
};

struct Command {
    CommandType type{};
    std::uint8_t pad = 0;
    std::uint8_t control = 0;
    PadParam param{};
    RoomParam roomParam{};
    LevelTarget target{};
    ClockSource clockSource{};
    float value = 0.0f;
    float pitch = kDefaultPitch;
    const Sample* sample = nullptr;
    CompiledSong* song = nullptr;
    SynthProgram* program = nullptr;
    EffectChain* effects = nullptr;
    std::uint8_t slot = 0;
    std::uint8_t effectParam = 0;
    std::int64_t timestampNs = 0;
};

namespace cmd {
inline Command make(CommandType t) {
    Command c;
    c.type = t;
    return c;
}
inline Command noteOn(int pad, float velocity, float pitch = kDefaultPitch) {
    Command c = make(CommandType::NoteOn);
    c.pad = static_cast<std::uint8_t>(pad);
    c.value = velocity;
    c.pitch = pitch;
    return c;
}
inline Command setPadLevelTarget(int pad, LevelTarget target) {
    Command c = make(CommandType::SetPadLevelTarget);
    c.pad = static_cast<std::uint8_t>(pad);
    c.target = target;
    return c;
}
inline Command noteOff(int pad) {
    Command c = make(CommandType::NoteOff);
    c.pad = static_cast<std::uint8_t>(pad);
    return c;
}
inline Command padPressure(int pad, float pressure) {
    Command c = make(CommandType::PadPressure);
    c.pad = static_cast<std::uint8_t>(pad);
    c.value = pressure;
    return c;
}
inline Command padValue(CommandType type, int pad, float value) {
    Command c = make(type);
    c.pad = static_cast<std::uint8_t>(pad);
    c.value = value;
    return c;
}
inline Command padControl(int pad, int control, float value) {
    Command c = padValue(CommandType::PadControl, pad, value);
    c.control = static_cast<std::uint8_t>(control);
    return c;
}
inline Command setPadProgram(int pad, SynthProgram* program) {
    Command c = make(CommandType::SetPadProgram);
    c.pad = static_cast<std::uint8_t>(pad);
    c.program = program;
    return c;
}
inline Command setPadEffects(int pad, EffectChain* effects) {
    Command c = make(CommandType::SetPadEffects);
    c.pad = static_cast<std::uint8_t>(pad);
    c.effects = effects;
    return c;
}
inline Command setPadEffectParam(int pad, int slot, int param, float value) {
    Command c = make(CommandType::SetPadEffectParam);
    c.pad = static_cast<std::uint8_t>(pad);
    c.slot = static_cast<std::uint8_t>(slot);
    c.effectParam = static_cast<std::uint8_t>(param);
    c.value = value;
    return c;
}
inline Command assignSample(int pad, const Sample* sample) {
    Command c = make(CommandType::AssignSample);
    c.pad = static_cast<std::uint8_t>(pad);
    c.sample = sample;
    return c;
}
inline Command setPadParam(int pad, PadParam param, float value) {
    Command c = make(CommandType::SetPadParam);
    c.pad = static_cast<std::uint8_t>(pad);
    c.param = param;
    c.value = value;
    return c;
}
inline Command setRoomParam(RoomParam param, float value) {
    Command c = make(CommandType::SetRoomParam);
    c.roomParam = param;
    c.value = value;
    return c;
}
inline Command pinView(int pad, bool pinned) {
    Command c = make(CommandType::PinView);
    c.pad = static_cast<std::uint8_t>(pad);
    c.value = pinned ? 1.0f : 0.0f;
    return c;
}
inline Command setTempo(double bpm) {
    Command c = make(CommandType::SetTempo);
    c.value = static_cast<float>(bpm);
    return c;
}
inline Command setClockSource(ClockSource source) {
    Command c = make(CommandType::SetClockSource);
    c.clockSource = source;
    return c;
}
inline Command setSong(CompiledSong* song) {
    Command c = make(CommandType::SetSong);
    c.song = song;
    return c;
}
inline Command midiClockTick(std::int64_t timestampNs) {
    Command c = make(CommandType::MidiClockTick);
    c.timestampNs = timestampNs;
    return c;
}
} // namespace cmd

// Messages sent *from* the audio thread back to the control thread.
enum class EventType : std::uint8_t {
    PadTriggered,          // pad, value = velocity
    Beat,                  // position = beat number since the start of the sequence
    CountInBeat,           // position = count-in beat 0..beatsPerBar-1
    TransportStateChanged, // value = TransportState
    RecordingChanged,      // value = 1 recording/armed, 0 off
    TempoChanged,          // value = BPM
    PadFreePlayChanged,    // pad, value: 1 = free play (the engine changed it, see RecordClearPad)

    // Live playing to record into the song (the control thread writes it; see TakeRecorder).
    // id = sequence id, position = tick in that sequence, reverse = it was playing backwards.
    RecordNoteOn,   // pad, value = velocity, pitch
    RecordNoteOff,  // pad (sent for every recorded note-on, at the latest when the playhead stops)
    RecordPressure, // pad, value = pressure
    RecordControl,  // pad, control, value as for CommandType::PadControl
    RecordClearPad, // pad: a pad in free play is being recorded afresh; empty its channels
};

struct EngineEvent {
    EventType type{};
    std::uint8_t pad = 0;
    std::uint8_t control = 0;
    float value = 0.0f;
    float pitch = kDefaultPitch;
    std::int64_t position = 0;
    std::uint32_t id = 0;
    bool reverse = false;
};

} // namespace totem
