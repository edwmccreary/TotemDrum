#pragma once

#include "totem/engine/Song.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace totem {

// A Song flattened for the audio thread, plus the audio thread's playback state for it.
//
// Built on the control thread by compileSong(), handed to the engine with cmd::setSong(), and
// from then on touched only by the audio thread until it is replaced and retired (freed once
// the engine has moved past it, like samples in SampleBank).
//
// `prev` fields index the previously published CompiledSong, so the audio thread can carry
// playback state (positions, held notes) across edits made while playing, e.g. recording.
struct CompiledSong {
    struct Seq {
        std::uint32_t id = 0;
        std::int64_t length = 1, loopStart = 0, loopEnd = 1;
        bool reverse = false;
        double speed = 1.0;
        bool active = true;
        int firstChannel = 0, channelCount = 0;
        int prev = -1;
        // Playback state. Local elapsed ticks L = anchorL + speed * (songPos - anchorSongPos).
        double anchorL = 0.0, anchorSongPos = 0.0;
        double L = 0.0; // processed up to here
    };

    struct Chan {
        std::uint32_t id = 0;
        int seq = 0;
        ChannelKind kind = ChannelKind::Gate;
        int control = 0;
        std::vector<Point> points;
        int laneSource = -1; // Gate and Pitch channels
        int slot = -1;       // Velocity, Pressure, PitchWheel, Control channels
        int prev = -1;
        // Playback state.
        int cursor = 0;
        float value = 0.0f;
    };

    // One sequence track driving one instrument lane: its gate (and optional pitch) channel.
    struct LaneSource {
        int seq = 0;
        std::uint32_t seqId = 0, trackId = 0;
        int instrument = 0, lane = 0;
        int gate = -1, pitch = -1; // channel indices
        int mixLane = 0;
        int prev = -1;
        // Playback state.
        bool gateOn = false;   // logical gate
        bool trigger = false;  // a note starts in this batch
        bool dirty = false;
        bool sounding = false; // a note from this source is held on the instrument
        float soundingPitch = kDefaultPitch;
    };

    // An instrument lane driven by one or more LaneSources. Notes are reference counted per
    // pitch, so a note is on while any sequence holds it.
    struct MixLane {
        int instrument = 0, lane = 0;
        int velocitySlot = -1;
        int firstNote = 0, noteCapacity = 0;
        int prev = -1;
    };

    struct Note {
        float pitch = 0.0f;
        int count = 0;
        std::uint64_t triggeredInBatch = 0;
    };

    // A continuous instrument input (velocity, pressure, ...) and the channels feeding it.
    // Its value is the average of the non-zero values of the channels in active sequences.
    struct Slot {
        int instrument = 0, lane = 0;
        ChannelKind kind = ChannelKind::Velocity;
        int control = 0;
        int firstContributor = 0, contributorCount = 0;
        int prev = -1;
        // Playback state.
        float value = 0.0f;
        bool dirty = false;
    };

    std::vector<Seq> sequences;
    std::vector<Chan> channels;
    std::vector<LaneSource> laneSources;
    std::vector<MixLane> mixLanes;
    std::vector<Note> notes;
    std::vector<Slot> slots;
    std::vector<int> contributors; // channel indices, grouped per slot
    int recordSequence = -1;
};

// `previous` is the CompiledSong last handed to the engine (or nullptr); it is only read.
std::unique_ptr<CompiledSong> compileSong(const Song& song, const CompiledSong* previous);

} // namespace totem
