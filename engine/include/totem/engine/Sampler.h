#pragma once

#include "totem/engine/Config.h"
#include "totem/engine/Instrument.h"
#include "totem/engine/PadSettings.h"
#include "totem/engine/Room.h"
#include "totem/engine/Sample.h"
#include "totem/engine/Voice.h"

#include <array>
#include <cstdint>

namespace totem {

// The pad sample player: one lane per pad, each with its own sample and settings.
// Lane inputs: Gate (via noteOn/noteOff), Pitch (transposes the sample), Velocity, Pressure, and
// Control kReleaseTimeControl for pads in Gate mode:
//   0.5 (or 0, not set)  the pad's own release time, starting at note-off
//   above 0.5            longer, up to ringing out completely at 1
//   below 0.5            shorter, and the sound is also damped while the note is still held
// The release time of a note is fixed at note-off, except that damping still reaches notes that
// are ringing.
class Sampler final : public Instrument {
public:
    void prepare(double sampleRate) override;

    bool noteOn(int pad, float pitch, float velocity, NoteSource source) noexcept override;
    // Gate-mode pads only. Live: releases the pad's live voices. Sequencer: releases the pad's
    // sequenced voices at that pitch.
    void noteOff(int pad, float pitch, NoteSource source) noexcept override;
    void setValue(int pad, ChannelKind kind, int control, float value, NoteSource source) noexcept override;

    // Releases every voice of a pad that came from `source`, whatever its pitch.
    void releasePad(int pad, NoteSource source) noexcept;

    void render(float* outL, float* outR, int numFrames) noexcept override { render(outL, outR, numFrames, nullptr); }
    // Pads in the room go to their bus in `room` instead (nullptr = every pad to outL/outR).
    void render(float* outL, float* outR, int numFrames, Room* room) noexcept;
    void fadeOutAll(int samples) noexcept override;
    void killAll() noexcept override;
    int activeVoiceCount() const noexcept override;

    // Stops every voice still reading the old sample, so the audio thread no longer refers to it.
    void assignSample(int pad, const Sample* sample) noexcept;
    void setPadParam(int pad, PadParam param, float value) noexcept;
    // What Control kLevelControl changes when a note starts (only pad settings, for samples).
    void setLevelTarget(int pad, const LevelTarget& target) noexcept;

private:
    struct Pad {
        const Sample* sample = nullptr;
        PadSettings settings;
        std::array<float, 2> releaseTime{0.5f, 0.5f}; // per NoteSource
        LevelTarget levelTarget;
        std::array<float, 2> level{}; // per NoteSource, 0 = not set
    };

    static bool valid(int pad) noexcept { return pad >= 0 && pad < kNumPads; }
    Voice& allocateVoice() noexcept;
    void setReleaseTime(int pad, float value, NoteSource source) noexcept;
    void applyReleaseTime(Voice& voice) const noexcept;

    double sampleRate_ = 48000.0;
    std::array<Pad, kNumPads> pads_{};
    std::array<Voice, kMaxVoices> voices_{};
    std::uint64_t voiceOrder_ = 0;
};

} // namespace totem
