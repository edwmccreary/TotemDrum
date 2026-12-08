#pragma once

#include "totem/engine/Clock.h"
#include "totem/engine/Commands.h"
#include "totem/engine/Config.h"
#include "totem/engine/PadSettings.h"
#include "totem/engine/SpscQueue.h"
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
class Engine {
public:
    static constexpr std::size_t kCommandQueueSize = 1024;
    static constexpr std::size_t kEventQueueSize = 1024;

    Engine();

    void prepare(double sampleRate) noexcept;
    double sampleRate() const noexcept { return sampleRate_; }

    // Audio thread. Overwrites outL/outR with numFrames of output.
    void process(float* outL, float* outR, int numFrames) noexcept;

    bool pushCommand(CommandSource source, const Command& command) noexcept;
    bool popEvent(EngineEvent& event) noexcept;

    // Incremented after each process() call; used to free samples safely (see SampleBank).
    std::uint64_t blocksProcessed() const noexcept { return blocksProcessed_.load(std::memory_order_acquire); }
    int activeVoiceCount() const noexcept { return activeVoices_.load(std::memory_order_relaxed); }

private:
    struct PadState {
        const Sample* sample = nullptr;
        PadSettings settings;
    };

    void drainCommands() noexcept;
    void handleCommand(const Command& c) noexcept;
    void noteOn(int pad, float velocity) noexcept;
    void renderVoices(float* outL, float* outR, int numFrames) noexcept;
    void onTick(std::int64_t tick) noexcept;
    void postEvent(EventType type, int pad = 0, float value = 0.0f, std::int64_t position = 0) noexcept;
    Voice& allocateVoice() noexcept;

    double sampleRate_ = 48000.0;
    Clock clock_;
    std::array<PadState, kNumPads> pads_{};
    std::array<Voice, kMaxVoices> voices_{};
    std::uint64_t voiceOrder_ = 0;
    double lastReportedTempo_ = 0.0;

    std::array<SpscQueue<Command, kCommandQueueSize>, static_cast<std::size_t>(CommandSource::Count)> commands_;
    SpscQueue<EngineEvent, kEventQueueSize> events_;

    std::atomic<std::uint64_t> blocksProcessed_{0};
    std::atomic<int> activeVoices_{0};
};

} // namespace totem
