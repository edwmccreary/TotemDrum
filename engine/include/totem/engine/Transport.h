#pragma once

#include <cstdint>

namespace totem {

// Playhead state. "Paused" and "stopped" are the same thing: the playhead is not moving but
// keeps its position, and sounds already playing keep ringing.
enum class TransportState : std::uint8_t {
    Stopped,
    CountIn, // metronome counting in one bar before the playhead moves (recording armed)
    Playing,
};

} // namespace totem
