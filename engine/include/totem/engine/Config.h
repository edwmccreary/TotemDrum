#pragma once

namespace totem {

inline constexpr int kNumPads = 8; // one sampler pad per touch pad
inline constexpr int kMaxVoices = 64;
inline constexpr int kMaxInstruments = 16; // slots in the instrument rack; slot 0 is the pad sampler

// Internal sequencer resolution (ticks per quarter note) and MIDI clock resolution.
inline constexpr int kInternalPpqn = 96;
inline constexpr int kMidiClockPpqn = 24;
inline constexpr int kInternalTicksPerMidiTick = kInternalPpqn / kMidiClockPpqn;

inline constexpr double kMinTempo = 20.0;
inline constexpr double kMaxTempo = 300.0;

} // namespace totem
