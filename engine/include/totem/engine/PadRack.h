#pragma once

#include "totem/engine/Sampler.h"
#include "totem/engine/synth/PercussionSynth.h"

namespace totem {

// The instrument the pads play (rack slot 0). Each lane is a pad, and goes to its sample or to
// its calculated instrument. The recorded notes belong to the pad, so they stay when the sound
// changes.
class PadRack final : public Instrument {
public:
    void prepare(double sampleRate) override {
        sampler.prepare(sampleRate);
        synth.prepare(sampleRate);
    }
    bool noteOn(int pad, float pitch, float velocity, NoteSource source) noexcept override {
        if (pad < 0 || pad >= kNumPads)
            return false;
        return synth.hasProgram(pad) ? synth.noteOn(pad, pitch, velocity, source)
                                     : sampler.noteOn(pad, pitch, velocity, source);
    }
    void noteOff(int pad, float pitch, NoteSource source) noexcept override { sampler.noteOff(pad, pitch, source); }
    void setValue(int pad, ChannelKind kind, int control, float value, NoteSource source) noexcept override {
        sampler.setValue(pad, kind, control, value, source);
        synth.setValue(pad, kind, control, value, source);
    }
    void render(float* outL, float* outR, int numFrames) noexcept override { render(outL, outR, numFrames, nullptr); }
    // Pads in the room go to their bus in `room` instead (nullptr = every pad to outL/outR).
    void render(float* outL, float* outR, int numFrames, Room* room) noexcept {
        sampler.render(outL, outR, numFrames, room);
        synth.render(outL, outR, numFrames, room);
    }
    void fadeOutAll(int samples) noexcept override {
        sampler.fadeOutAll(samples);
        synth.fadeOutAll(samples);
    }
    void killAll() noexcept override {
        sampler.killAll();
        synth.killAll();
    }
    int activeVoiceCount() const noexcept override { return sampler.activeVoiceCount() + synth.activeVoiceCount(); }

    void setPadParam(int pad, PadParam param, float value) noexcept {
        sampler.setPadParam(pad, param, value);
        synth.setPadParam(pad, param, value);
    }

    void setLevelTarget(int pad, const LevelTarget& target) noexcept {
        sampler.setLevelTarget(pad, target);
        synth.setLevelTarget(pad, target);
    }

    Sampler sampler;
    PercussionSynth synth;
};

} // namespace totem
