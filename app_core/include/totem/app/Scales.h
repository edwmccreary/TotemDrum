#pragma once

#include <array>
#include <cstddef>
#include <iterator>
#include <string>

namespace totem::app {

// Scales for pad control mode: the 8 pads play the scale upwards from the root note.
struct Scale {
    const char* name;
    std::array<int, 12> steps; // semitones above the root, one octave
    int count;

    // Semitones above the root of the note `index` steps up (it carries on into the next octaves).
    int degree(int index) const { return steps[static_cast<std::size_t>(index % count)] + 12 * (index / count); }
};

inline constexpr Scale kScales[] = {
    {"Major", {0, 2, 4, 5, 7, 9, 11}, 7},
    {"Natural minor", {0, 2, 3, 5, 7, 8, 10}, 7},
    {"Harmonic minor", {0, 2, 3, 5, 7, 8, 11}, 7},
    {"Dorian", {0, 2, 3, 5, 7, 9, 10}, 7},
    {"Mixolydian", {0, 2, 4, 5, 7, 9, 10}, 7},
    {"Major pentatonic", {0, 2, 4, 7, 9}, 5},
    {"Minor pentatonic", {0, 3, 5, 7, 10}, 5},
    {"Blues", {0, 3, 5, 6, 7, 10}, 6},
    {"Chromatic", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, 12},
};
inline constexpr int kNumScales = static_cast<int>(std::size(kScales));

// Root notes are in semitones from the instrument's own pitch, which counts as C4: a marimba
// plays C4 there, a sample plays as recorded.
inline constexpr int kLowestRoot = -12; // C3
inline constexpr int kHighestRoot = 11; // B4

inline std::string noteName(int semitonesFromC4) {
    static constexpr const char* kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int n = semitonesFromC4 + 120; // stay positive for % and /
    return std::string(kNames[n % 12]) + std::to_string(n / 12 - 6);
}

} // namespace totem::app
