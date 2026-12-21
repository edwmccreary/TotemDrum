#pragma once

#include "totem/engine/Clock.h"
#include "totem/engine/Commands.h"
#include "totem/engine/Config.h"
#include "totem/engine/Effects.h"
#include "totem/engine/Instrument.h"
#include "totem/engine/PadRack.h"
#include "totem/engine/PadSettings.h"
#include "totem/engine/Room.h"
#include "totem/engine/Sample.h"
#include "totem/engine/Sequencer.h"
#include "totem/engine/SpscQueue.h"
#include "totem/engine/Transport.h"
#include "totem/engine/TripleBuffer.h"
#include "totem/engine/Voice.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace totem {

// Each command producer thread gets its own queue, so every queue stays single-producer.
enum class CommandSource : std::uint8_t {
    Control = 0, // UI / control-surface thread
    Midi = 1,    // MIDI input callback thread
    Count
};

// The real-time audio engine. It knows nothing about audio devices, MIDI ports or GUIs:
// the platform layer calls process() and other threads talk to it only through queues.
//
// Threading rules:
//   - process() runs on the audio thread and never allocates, locks or blocks.
//   - pushCommand(source, ...) may be called by exactly one thread per source.
//   - popEvent() may be called by exactly one thread (the control thread).
//   - prepare() must not run concurrently with process().
//   - the state getters (transportState(), ...) may be called from any thread.
//
// Transport rules:
//   - Play always starts the playhead from the beginning. If the playhead was already moving,
//     recording is switched off first; if it was stopped and recording is armed, the metronome
//     counts in one bar before the playhead moves.
//   - TogglePause stops the playhead (keeping its position) or resumes from that position,
//     counting in first if recording is armed. Stopping/pausing always switches recording off.
//   - ToggleRecording while the playhead moves punches in/out immediately; while stopped it arms.
//   - Stopping never cuts sounds that are already playing.
//   - The metronome always clicks during count-in and recording; during normal playback only
//     when enabled with SetMetronome.
//
// Pad rules:
//   - A pad plays immediately when struck. While it stays held and has a repeat interval
//     (PadRepeat), it plays again on every multiple of that interval in song time, at the same
//     velocity. With the playhead stopped, the first pad struck sets the timing and the others
//     line up with it. A repeat less than half an interval after the strike is skipped, so a
//     strike just ahead of the beat doesn't sound twice.
//   - Repeats are recorded like strikes.
//   - A pad in free play ignores the sequencer's notes, and playing it isn't recorded.
//
// Instruments live in a rack shared by every sequence (slot 0 is the PadRack; the live pads play
// it). The Sequencer plays the song set with SetSong; while recording, live pad playing is
// reported back as Record* events for the control thread to write into the song.
class Engine : private SequencerOutput {
public:
    static constexpr std::size_t kCommandQueueSize = 1024;
    static constexpr std::size_t kEventQueueSize = 1024;
    static constexpr double kStopAllFadeSeconds = 0.005;
    static constexpr double kLimiterRecoverySeconds = 0.1;

    Engine();

    void prepare(double sampleRate);
    // The sample rate it was last prepared for; may be read from any thread.
    double sampleRate() const noexcept { return preparedRate_.load(std::memory_order_relaxed); }

    // Audio thread. Overwrites outL/outR with numFrames of output.
    // `padForces` is for instruments with a Force Input node, e.g. played by an electronic mallet:
    // either nullptr, or kNumPads pointers to numFrames of force in newtons (each may be nullptr).
    void process(float* outL, float* outR, int numFrames, const float* const* padForces = nullptr) noexcept;

    bool pushCommand(CommandSource source, const Command& command) noexcept;
    bool popEvent(EngineEvent& event) noexcept;

    // Live state, readable from any thread.
    TransportState transportState() const noexcept { return transportStateOut_.load(std::memory_order_relaxed); }
    bool isRecording() const noexcept { return recordingOut_.load(std::memory_order_relaxed); }
    std::int64_t songTick() const noexcept { return songTickOut_.load(std::memory_order_relaxed); }
    int activeVoiceCount() const noexcept { return activeVoices_.load(std::memory_order_relaxed); }
    // Song position in song ticks (kInternalPpqn per beat), with sub-tick precision.
    double songPosition() const noexcept { return songPositionOut_.load(std::memory_order_relaxed); }
    int beatsPerBar() const noexcept { return beatsPerBar_; }

    // What the pad struck last is doing, for drawing it: true and a copy in `out` if there is a
    // newer picture than last time. Updated every kViewSeconds. One reader thread.
    static constexpr double kViewSeconds = 0.004;
    bool readInstrumentView(InstrumentView& out) noexcept { return view_.read(out); }

    // Incremented after each process() call; used to free samples safely (see SampleBank).
    std::uint64_t blocksProcessed() const noexcept { return blocksProcessed_.load(std::memory_order_acquire); }

private:
    void buildMetronomeClicks();
    void drainCommands() noexcept;
    void handleCommand(const Command& c) noexcept;
    void liveNoteOn(int pad, float velocity, float pitch) noexcept;
    void liveNoteOff(int pad) noexcept;
    void livePressure(int pad, float pressure) noexcept;
    void liveControl(int pad, int control, float value) noexcept;
    void updateFollowSequencer() noexcept;
    void playLiveNote(int pad, float velocity) noexcept;
    void endLiveNote(int pad) noexcept;
    void setFreePlay(int pad, bool freePlay) noexcept;
    void repeatHeldPads(std::int64_t gridTick) noexcept;
    void updateIdleClock() noexcept;
    bool isRecorded(int pad) const noexcept { return (recordedHeld_ & (1u << pad)) != 0; }
    void renderVoices(float* outL, float* outR, int numFrames) noexcept;
    void limit(float* outL, float* outR, int numFrames) noexcept;
    void onTick() noexcept;
    void watchPad(int pad, float velocity) noexcept; // a strike: the picture shows this pad now
    void publishView(int numFrames) noexcept;
    void postEvent(EventType type, int pad = 0, float value = 0.0f, std::int64_t position = 0) noexcept;
    bool postRecordEvent(EventType type, int pad, float value, int control = 0, float pitch = kDefaultPitch) noexcept;
    void closeRecordedNotes() noexcept;
    void closeRecordedHands() noexcept;
    double currentSongPosition() const noexcept;
    bool sequencerPlaying() const noexcept { return state_ == TransportState::Playing && sequencer_.running(); }

    // SequencerOutput
    void sequencerNoteOn(int instrument, int lane, float pitch, float velocity) noexcept override;
    void sequencerNoteOff(int instrument, int lane, float pitch) noexcept override;
    void sequencerValue(int instrument, int lane, ChannelKind kind, int control, float value) noexcept override;

    // Transport
    void play() noexcept;
    void rewind() noexcept;
    void togglePause() noexcept;
    void stopPlayhead() noexcept;
    void startPlayhead(bool allowCountIn) noexcept;
    void setState(TransportState state) noexcept;
    void setRecording(bool recording) noexcept;
    void playClick(bool accent) noexcept;

    double sampleRate_ = 48000.0;
    std::atomic<double> preparedRate_{48000.0};
    Clock clock_;
    PadRack pads_;
    Room room_; // where the pads in the room are heard (see Room.h)
    // Each pad's effects (owned by the control thread), and each pad's own sound while it is rendered.
    std::array<EffectChain*, kNumPads> padEffects_{};
    std::array<std::array<float, Room::kMaxBlock>, kNumPads> padLeft_{};
    std::array<std::array<float, Room::kMaxBlock>, kNumPads> padRight_{};
    std::array<Instrument*, kMaxInstruments> rack_{};
    Sequencer sequencer_;
    double lastReportedTempo_ = 0.0;

    TransportState state_ = TransportState::Stopped;
    bool recording_ = false;
    std::int64_t songTick_ = 0;    // next song tick to play
    double tickPos_ = 0.0;         // song position of the tick that fired last
    std::int64_t countInTick_ = 0; // ticks elapsed in the current count-in
    int beatsPerBar_ = 4;
    std::uint32_t recordedHeld_ = 0; // pads whose recorded note-on still needs its note-off

    // A live pad, as the player is holding it.
    struct LivePad {
        bool held = false;
        bool freePlay = false;
        float velocity = 0.0f;
        float pitch = kDefaultPitch; // of the note being played
        float pressure = 0.0f;
        std::array<float, kNumPadControls> controls{0.5f}; // in the order of kPadControls
        int repeatTicks = 0;   // 0 = no repeats
        double struckAt = 0.0; // elapsedTicks_ at the strike
    };
    std::array<LivePad, kNumPads> livePads_{};
    double elapsedTicks_ = 0.0;  // runs all the time, also with the playhead stopped
    Clock idleClock_;            // times repeats while the playhead is stopped
    std::int64_t idleTick_ = 0;

    float limiterGain_ = 1.0f;
    float mainVolume_ = 1.0f;       // as heard now: glides to the target over each block
    float mainVolumeTarget_ = 1.0f;
    bool metronomeInPlayback_ = false;
    float metronomeLevel_ = 0.5f;
    Sample clickAccent_;
    Sample clickNormal_;
    Voice metronomeVoice_;

    std::array<SpscQueue<Command, kCommandQueueSize>, static_cast<std::size_t>(CommandSource::Count)> commands_;
    SpscQueue<EngineEvent, kEventQueueSize> events_;

    TripleBuffer<InstrumentView> view_;
    int viewPad_ = -1;
    bool viewPinned_ = false; // PinView: viewPad_ stays, whatever is struck
    std::uint32_t viewHits_ = 0;
    float viewVelocity_ = 0.0f;
    int viewFrames_ = 0; // since the last picture

    std::atomic<std::uint64_t> blocksProcessed_{0};
    std::atomic<int> activeVoices_{0};
    std::atomic<TransportState> transportStateOut_{TransportState::Stopped};
    std::atomic<bool> recordingOut_{false};
    std::atomic<std::int64_t> songTickOut_{0};
    std::atomic<double> songPositionOut_{0.0};
};

} // namespace totem
