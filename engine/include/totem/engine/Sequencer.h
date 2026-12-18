#pragma once

#include "totem/engine/CompiledSong.h"
#include "totem/engine/Instrument.h"

#include <cstdint>

namespace totem {

// Where the sequencer's notes and values go (the engine routes them to the instrument rack).
class SequencerOutput {
public:
    virtual void sequencerNoteOn(int instrument, int lane, float pitch, float velocity) noexcept = 0;
    virtual void sequencerNoteOff(int instrument, int lane, float pitch) noexcept = 0;
    virtual void sequencerValue(int instrument, int lane, ChannelKind kind, int control, float value) noexcept = 0;

protected:
    ~SequencerOutput() = default;
};

// Plays every active sequence of a CompiledSong against the song position. Audio thread only.
//
// The song position is measured in song ticks (kInternalPpqn per beat) since the playhead
// started; the engine passes it in with sub-tick precision. Each sequence maps it to its own
// position through its speed, direction and loop region.
//
// Playback rules:
//   - A sequence plays 0 -> length once, then loops loopStart -> loopEnd (reversed: length -> 0,
//     then loopEnd -> loopStart). Notes still held at a loop boundary are released there.
//   - Playing backwards, each note starts where it originally ended (its gate is crossed from
//     the other side) and samples still play forwards.
//   - When the playhead starts, or a sequence wraps, notes whose gate is on at that position
//     start immediately.
//   - Several sequences may drive the same instrument lane:
//       gate:   a note is on while any sequence holds it; triggers in the same instant merge.
//       pitch:  not averaged; different pitches are separate notes, as on a keyboard.
//       others: the average of the non-zero values of the active sequences (0 if none).
class Sequencer {
public:
    void setOutput(SequencerOutput* output) noexcept { output_ = output; }

    // Swaps in a new song, carrying playback state over from the current one. The caller keeps
    // the old song alive until the audio thread can no longer be using it.
    void setSong(CompiledSong* song) noexcept;
    CompiledSong* song() const noexcept { return song_; }

    // Back to the start of every sequence; takes effect at the next start().
    void rewind() noexcept;
    // Begins playing at `songPos` (after rewind(), every sequence starts from its beginning).
    void start(double songPos) noexcept;
    // Releases every held note; positions are kept, so start() resumes.
    void stop() noexcept;
    bool running() const noexcept { return running_; }

    // Plays everything up to and including `songPos`.
    void advanceTo(double songPos) noexcept;
    // Song ticks from the current position to the next point or loop boundary (huge if none).
    double ticksUntilNextEvent() const noexcept;

    // Where live playing is recorded right now, in the record sequence's ticks. The tick is
    // rounded so that the point is already behind the playhead (it never plays twice).
    struct RecordPosition {
        std::uint32_t sequenceId = 0;
        std::int64_t tick = 0;
        bool reverse = false;
    };
    bool recordPosition(RecordPosition& out) const noexcept;

    double songPosition() const noexcept { return songPos_; }

private:
    struct Region {
        double begin;      // L where this pass/loop iteration started
        double end;        // L where it ends
        std::int64_t from; // region in sequence ticks, [from, to)
        std::int64_t to;
    };

    static double localElapsed(const CompiledSong::Seq& s, double songPos) noexcept;
    static Region regionOf(const CompiledSong::Seq& s, double L) noexcept;
    static double positionIn(const CompiledSong::Seq& s, const Region& r, double L) noexcept;

    void processSequence(int seq, double targetL) noexcept;
    void crossPoints(int seq, const Region& r, double pos) noexcept;
    void seekSequence(int seq, double pos, bool triggerGates) noexcept;
    void releaseSequenceGates(int seq) noexcept;
    void applyValue(int channel, float value, bool isTrigger) noexcept;
    void resolve() noexcept;
    void startNote(CompiledSong::LaneSource& ls) noexcept;
    void releaseNote(CompiledSong::LaneSource& ls) noexcept;
    void recomputeSlot(CompiledSong::Slot& slot, bool deliver) noexcept;

    CompiledSong* song_ = nullptr;
    SequencerOutput* output_ = nullptr;
    double songPos_ = 0.0;
    bool running_ = false;
    bool needsSeek_ = true;
    bool pending_ = false; // something to resolve
    std::uint64_t batch_ = 1;
};

} // namespace totem
