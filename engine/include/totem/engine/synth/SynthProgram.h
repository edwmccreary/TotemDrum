#pragma once

#include "totem/engine/synth/SynthPatch.h"

#include <memory>
#include <string>
#include <vector>

namespace totem {

namespace synth {
class Node;
}

// What the player is doing on one pad, as the instrument hears it.
struct PadControls {
    float position = 0.3f;     // striking finger on the strip, 0 = bottom .. 1 = top
    float size = 0.3f;         // its contact size
    float handPosition = 0.5f; // resting fingers
    float handAmount = 0.0f;   // 0 = nothing resting on the strip
    float pressure = 0.0f;
    float side = 0.0f; // -1 left .. 1 right
};

// A SynthPatch made ready to play. Created and destroyed on the control thread; everything else
// is called by the audio thread and is real-time safe.
//
// It is one physical instrument: hits add to what is still ringing, as on a real drum.
class SynthProgram {
public:
    ~SynthProgram();
    SynthProgram(const SynthProgram&) = delete;
    SynthProgram& operator=(const SynthProgram&) = delete;

    void prepare(double sampleRate) noexcept; // also silences it

    // Continues the sound of `old`, so an edit can be heard while the instrument rings.
    void adopt(const SynthProgram& old) noexcept;

    // A strike, sounding from the next sample rendered.
    void strike(float velocity) noexcept;

    struct RenderParams {
        PadControls controls;
        float semitones = 0.0f;       // pitch of the pad
        float gain = 1.0f;
        float pan = 0.0f;
        const float* force = nullptr; // newtons per sample for Force Input nodes, or nullptr
    };
    // Adds to outL/outR.
    void render(const RenderParams& params, float* outL, float* outR, int numFrames) noexcept;

    bool active() const noexcept { return active_; }
    void fadeOut(int samples) noexcept;
    void silence() noexcept;

private:
    friend std::unique_ptr<SynthProgram> compilePatch(const SynthPatch& patch, std::string& error);
    SynthProgram();

    std::vector<std::unique_ptr<synth::Node>> nodes_; // in the order they are calculated
    bool hasForceInput_ = false;
    double sampleRate_ = 48000.0;
    bool active_ = false;
    bool struck_ = false;
    float velocity_ = 0.0f;
    int quietSamples_ = 0;
    float fadeGain_ = 1.0f;
    float fadeStep_ = 0.0f; // > 0 while fading out
};

// Returns nullptr and an explanation if the patch breaks a rule.
std::unique_ptr<SynthProgram> compilePatch(const SynthPatch& patch, std::string& error);

} // namespace totem
