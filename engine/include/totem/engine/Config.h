#pragma once

namespace totem {

inline constexpr int kNumPads = 16;
inline constexpr int kMaxVoices = 64;

// Internal sequencer resolution (ticks per quarter note) and MIDI clock resolution.
inline constexpr int kInternalPpqn = 96;
inline constexpr int kMidiClockPpqn = 24;
inline constexpr int kInternalTicksPerMidiTick = kInternalPpqn / kMidiClockPpqn;

inline constexpr double kMinTempo = 20.0;
inline constexpr double kMaxTempo = 300.0;

} // namespace totem
