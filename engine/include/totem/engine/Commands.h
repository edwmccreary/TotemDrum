#pragma once

#include "totem/engine/Clock.h"
#include "totem/engine/PadSettings.h"

#include <cstdint>

namespace totem {

struct Sample;

// Messages sent *to* the audio thread. Plain data so they can travel through an SpscQueue.
enum class CommandType : std::uint8_t {
    NoteOn,       // pad, value = velocity 0..1
    NoteOff,      // pad
    PadPressure,  // pad, value = pressure 0..1 (continuous, from the pressure-sensitive pad)
    AssignSample, // pad, sample (may be nullptr to clear)
    SetPadParam,  // pad, param, value
    SetTempo,     // value = BPM (internal clock)
    SetClockSource,
    TransportStart,
    TransportStop,
    TransportContinue,
    MidiClockTick, // timestampNs = host time the 0xF8 byte arrived
    MidiStart,
    MidiStop,
    MidiContinue,
    AllNotesOff,
};

struct Command {
    CommandType type{};
    std::uint8_t pad = 0;
    PadParam param{};
    ClockSource clockSource{};
    float value = 0.0f;
    const Sample* sample = nullptr;
    std::int64_t timestampNs = 0;
};

namespace cmd {
inline Command make(CommandType t) {
    Command c;
    c.type = t;
    return c;
}
inline Command noteOn(int pad, float velocity) {
    Command c = make(CommandType::NoteOn);
    c.pad = static_cast<std::uint8_t>(pad);
    c.value = velocity;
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
inline Command midiClockTick(std::int64_t timestampNs) {
    Command c = make(CommandType::MidiClockTick);
    c.timestampNs = timestampNs;
    return c;
}
} // namespace cmd

// Messages sent *from* the audio thread back to the control thread.
enum class EventType : std::uint8_t {
    PadTriggered,     // pad, value = velocity
    Beat,             // position = beat number since transport start
    TransportStarted,
    TransportStopped,
    TempoChanged,     // value = BPM
};

struct EngineEvent {
    EventType type{};
    std::uint8_t pad = 0;
    float value = 0.0f;
    std::int64_t position = 0;
};

} // namespace totem
