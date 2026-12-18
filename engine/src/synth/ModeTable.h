#pragma once

#include <array>

namespace totem::synth {

inline constexpr int kMaxModes = 96;

// The ways an ideal object can vibrate ("modes"), independent of its size and pitch.
// Places on the object run from -1 (one edge) through 0 (the centre) to 1 (the other edge).
// Shapes are scaled so that every mode moves as if it had the object's whole mass.
struct ModeTable {
    static constexpr int kPoints = 257;

    int count = 0;
    std::array<float, kMaxModes> naturalRatio{}; // frequency / lowest frequency of the plain object
    std::array<float, kMaxModes> tunedRatio{};   // the same for a harmonically tuned one
    std::array<float, kMaxModes> waveNumber{};   // how finely the mode divides the object
    std::array<float, kMaxModes> sound{};        // how strongly it is heard
    std::array<float, kMaxModes> air{};          // how much air it pushes
    std::array<std::array<float, kMaxModes>, kPoints> shape{}; // [place][mode]

    void shapesAt(float place, float* out) const noexcept; // kMaxModes values
};

// Built on first use; call from the control thread before the audio thread needs them.
const ModeTable& headModes(); // round membrane. Edge strikes stop just short of the rim.
const ModeTable& barModes();  // bar with free ends

} // namespace totem::synth
