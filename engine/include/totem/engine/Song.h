#pragma once

#include "totem/engine/Config.h"
#include "totem/engine/Instrument.h"

#include <cstdint>
#include <string>
#include <vector>

namespace totem {

// The editable song: plain data owned by the control thread. The audio thread never sees it
// directly; it plays a CompiledSong built from it (see compileSong()).
//
//   Song
//   └─ Sequence        length, loop region, direction, speed; several play at once
//      └─ Track        plays one instrument in the shared rack: one lane of it (e.g. one sampler
//         │            pad, with its own gate, pitch, velocity and pressure channels) or all lanes
//         └─ Channel   one value over time: gate, pitch, velocity, ...
//            └─ Point  (tick, value): the value holds until the next point
//
// Times are in sequence ticks, kInternalPpqn per beat at speed 1.

struct Point {
    std::int64_t tick = 0;
    float value = 0.0f;
};

struct Channel {
    std::uint32_t id = 0;
    int lane = 0;                          // instrument lane; only used if the track plays all lanes
    ChannelKind kind = ChannelKind::Gate;
    int control = 0;                       // control number, for ChannelKind::Control
    std::vector<Point> points;             // sorted by tick, at most one per tick

    // Sets the value at `tick`, replacing a point already there.
    void set(std::int64_t tick, float value);
    // Removes the point at `tick`, if any.
    void erase(std::int64_t tick);
    // Removes every point with first <= tick <= last.
    void eraseRange(std::int64_t first, std::int64_t last);
    // The point exactly at `tick`, or nullptr.
    const Point* at(std::int64_t tick) const;
    // Value while playing forwards through `tick` (0 before the first point).
    float valueAt(std::int64_t tick) const;
};

inline constexpr int kAllLanes = -1;

struct Track {
    std::uint32_t id = 0;
    int instrument = 0;    // index in the instrument rack
    int lane = kAllLanes;  // the one lane this track plays (e.g. a sampler pad), or kAllLanes
    std::vector<Channel> channels;

    // The lane a channel of this track drives.
    int laneOf(const Channel& c) const { return lane == kAllLanes ? c.lane : lane; }

    Channel* find(ChannelKind kind, int control = 0); // first channel of that kind
    const Channel* find(ChannelKind kind, int control = 0) const;
    Channel* find(int laneIndex, ChannelKind kind, int control = 0); // for tracks playing all lanes
    const Channel* find(int laneIndex, ChannelKind kind, int control = 0) const;
};

enum class PlayDirection : std::uint8_t { Forward, Reverse };

struct Sequence {
    std::uint32_t id = 0;
    std::string name;
    // Plays 0 -> length once, then loops loopStart -> loopEnd. Reversed: length -> 0, then
    // loopEnd -> loopStart.
    std::int64_t length = 4LL * 4 * kInternalPpqn; // 4 bars of 4/4
    std::int64_t loopStart = 0;
    std::int64_t loopEnd = 4LL * 4 * kInternalPpqn;
    PlayDirection direction = PlayDirection::Forward;
    double speed = 1.0;  // sequence ticks per song tick: 2 = double speed, 0.5 = half speed
    bool active = true;  // only active sequences play (and count when values are averaged)
    std::vector<Track> tracks;

    Track* findTrack(int instrument, int lane = kAllLanes);
    const Track* findTrack(int instrument, int lane = kAllLanes) const;
};

inline constexpr double kMinSequenceSpeed = 1.0 / 64.0;
inline constexpr double kMaxSequenceSpeed = 64.0;

struct Song {
    std::vector<Sequence> sequences;
    std::uint32_t recordSequenceId = 0; // the sequence live playing is recorded into
    std::uint32_t nextId = 1;

    std::uint32_t newId() { return nextId++; }
    Sequence* findSequence(std::uint32_t id);
    const Sequence* findSequence(std::uint32_t id) const;
    Sequence& addSequence(std::string name);

    // Finds or creates the track in `seq` that plays one lane of an instrument. A new track gets a
    // gate, pitch, velocity and pressure channel. An empty pitch channel plays the original pitch.
    Track& laneTrack(Sequence& seq, int instrument, int lane);

    // One empty 4-bar sequence, selected for recording.
    static Song makeDefault();
};

} // namespace totem
