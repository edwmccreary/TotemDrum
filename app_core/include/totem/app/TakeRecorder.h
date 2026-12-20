#pragma once

#include "totem/engine/Commands.h"
#include "totem/engine/Config.h"
#include "totem/engine/Instrument.h"
#include "totem/engine/Song.h"

#include <array>
#include <cstdint>

namespace totem::app {

// Writes the engine's Record* events into the song. Each pad is its own track in the sequence
// being recorded, with gate, pitch, velocity and pressure channels, plus a channel for each of
// kPadControls (side motion, finger position, ...) once the player has used it. Control thread only.
//
// Pitch: a pad's notes play at its own pitch (kDefaultPitch) unless they were played in pad control
// mode. Once one note of a track has a pitch of its own, every note start gets a pitch point.
//
// The pad lanes are monophonic: a recorded note replaces any note starts that it overlaps.
// When a sequence plays backwards, a note is written so that it plays back the same way: it
// begins (in forward time) where the pad was released and ends where it was struck.
class TakeRecorder {
public:
    static constexpr int kPadInstrument = 0;
    static constexpr float kPressureThreshold = 0.005f; // ignore smaller pressure changes

    // Returns true if the song changed.
    bool apply(Song& song, const EngineEvent& event);

private:
    struct Held {
        bool held = false;
        std::uint32_t sequenceId = 0;
        std::int64_t pressTick = 0;
        float velocity = 0.0f;
        float pitch = kDefaultPitch;
        float lastPressure = -1.0f;
        std::array<float, kNumPadControls> controls{};
    };

    static bool writeControl(Song& song, Sequence& seq, int pad, std::int64_t tick, int control, float value);
    static void writeNote(Song& song, Sequence& seq, int pad, std::int64_t start, std::int64_t end, float velocity,
                          float pitch);
    static void writePitch(Track& track, std::int64_t start, float pitch);

    std::array<Held, kNumPads> held_{};
};

} // namespace totem::app
