#pragma once

#include "totem/engine/Config.h"
#include "totem/engine/Instrument.h"
#include "totem/engine/PadSettings.h"
#include "totem/engine/Room.h"
#include "totem/engine/synth/SynthProgram.h"

#include <array>

namespace totem {

// Plays the pads that have a calculated instrument instead of a sample, one per pad.
//
// Lane inputs: Gate (a strike), Pitch, Velocity, Pressure and the Control numbers for side
// motion, finger position and size, and resting fingers (see Instrument.h). A strike uses the
// finger position of whoever played it (player or sequencer). Pressure, side motion and resting
// fingers follow whichever of the two is stronger. Note-off does nothing: a drum rings on.
class PercussionSynth final : public Instrument {
public:
    void prepare(double sampleRate) override;
    bool noteOn(int pad, float pitch, float velocity, NoteSource source) noexcept override;
    void noteOff(int, float, NoteSource) noexcept override {}
    void setValue(int pad, ChannelKind kind, int control, float value, NoteSource source) noexcept override;
    void render(float* outL, float* outR, int numFrames) noexcept override { render(outL, outR, numFrames, nullptr); }
    // Pads in the room go to their bus in `room` instead (nullptr = every pad to outL/outR).
    void render(float* outL, float* outR, int numFrames, Room* room) noexcept;
    void fadeOutAll(int samples) noexcept override;
    void killAll() noexcept override;
    int activeVoiceCount() const noexcept override;

    bool hasProgram(int pad) const noexcept { return pads_[static_cast<std::size_t>(pad)].program != nullptr; }
    bool shaken(int pad) const noexcept { return hasProgram(pad) && pads_[static_cast<std::size_t>(pad)].program->shaken(); }
    // Replaces the instrument on a pad (nullptr = none). The old one isn't used any more after this.
    void setProgram(int pad, SynthProgram* program) noexcept;
    void setPadParam(int pad, PadParam param, float value) noexcept; // Gain, Pan and Tune
    // Whether pressure, side motion and resting fingers from the sequencer count right now.
    void setFollowSequencer(int pad, bool follow) noexcept;
    // Force in newtons for the next render() call, or nullptr. For Force Input nodes.
    void setForce(int pad, const float* force) noexcept;
    // What Control kLevelControl changes on a pad: a pad setting or a node setting.
    void setLevelTarget(int pad, const LevelTarget& target) noexcept;
    // For drawing: the pad to describe (-1 = none), and its description.
    void watch(int pad) noexcept { watched_ = pad; }
    void fillView(InstrumentView& view) noexcept;

private:
    struct Pad {
        SynthProgram* program = nullptr;
        PadSettings settings;
        std::array<PadControls, 2> controls; // per NoteSource
        NoteSource lastStrike = NoteSource::Live;
        bool followSequencer = false;
        float notePitch = kDefaultPitch;
        const float* force = nullptr;
        LevelTarget levelTarget;
        // A sound cut short would click: its last value slides to 0 instead.
        float lastL = 0.0f, lastR = 0.0f;
        float tailL = 0.0f, tailR = 0.0f;
    };
    static PadControls currentControls(const Pad& pad) noexcept;

    double sampleRate_ = 48000.0;
    std::array<Pad, kNumPads> pads_{};
    int watched_ = -1;
};

} // namespace totem
