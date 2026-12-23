#pragma once

#include "totem/engine/synth/InstrumentView.h"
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
    // How far a finger on the pedal part of the strip lifts the foot: 0 = no finger (the foot rests
    // on the pedal, holding it down; let go, it falls back there) .. 1 = all the way up. A finger
    // at the bottom of the part is just above 0.
    float pedalLift = 0.0f;
    float level = 0.0f; // pad control mode: replaces one setting (see LevelTarget), 0 = none
    float scrape = 0.0f;         // a pressed finger dragged along the strip: 0 = none .. 1 = fast and firm
    float scrapePosition = 0.5f; // where it is
    float fingerDown = 0.0f;     // 1 while a finger is on the playing part of the strip (a hand near the head)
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
    // Starts rendering without a strike: something moved that may make a sound (the pedal).
    void wake() noexcept;

    struct RenderParams {
        PadControls controls;
        float semitones = 0.0f;       // pitch of the pad
        float gain = 1.0f;
        float pan = 0.0f;
        bool room = false;            // heard in the room: no panning (the Output node's Pan included)
        const float* force = nullptr; // newtons per sample for Force Input nodes, or nullptr
        // One node setting played with a value of its own (normalised 0..1), instead of the edited one.
        std::uint16_t overrideNode = 0;
        int overrideParam = -1; // -1 = none
        float overrideValue = 0.0f;
    };
    // Adds to outL/outR.
    void render(const RenderParams& params, float* outL, float* outR, int numFrames) noexcept;

    bool active() const noexcept { return active_; }
    bool shaken() const noexcept { return shaken_; } // side motion shakes it (it has Jingles)

    // For drawing: while watched, render() keeps how loud each node gets, and fillView() describes
    // the nodes and bodies.
    void watch(bool watched) noexcept { watched_ = watched; }
    void fillView(InstrumentView& view) noexcept;
    void fadeOut(int samples) noexcept;
    void silence() noexcept;

private:
    friend std::unique_ptr<SynthProgram> compilePatch(const SynthPatch& patch, std::string& error);
    SynthProgram();

    std::vector<std::unique_ptr<synth::Node>> nodes_; // in the order they are calculated
    bool hasForceInput_ = false;
    bool shaken_ = false;
    double sampleRate_ = 48000.0;
    bool active_ = false;
    bool watched_ = false;
    bool struck_ = false;
    float velocity_ = 0.0f;
    int quietSamples_ = 0;
    float fadeGain_ = 1.0f;
    float fadeStep_ = 0.0f; // > 0 while fading out
};

// Returns nullptr and an explanation if the patch breaks a rule.
std::unique_ptr<SynthProgram> compilePatch(const SynthPatch& patch, std::string& error);

} // namespace totem
