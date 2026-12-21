#pragma once

#include <cstdint>

// Logical IDs for front-panel controls and LEDs. Both the simulated and real control
// surfaces report/accept these, so app logic never depends on physical wiring.
// Extend as the panel design is finalised.
namespace totem::app::ids {

// Buttons
inline constexpr std::uint16_t kButtonPlay = 0;   // start the playhead from the beginning
inline constexpr std::uint16_t kButtonPause = 1;  // pause/resume; hold 1 s to stop all sounds
inline constexpr std::uint16_t kButtonRecord = 2; // toggle recording
inline constexpr std::uint16_t kButtonUndo = 3;   // undo the last recording

inline constexpr std::uint16_t kButtonPadBase = 16;      // pad buttons 1-8: kButtonPadBase + 0..7
inline constexpr std::uint16_t kButtonFunctionBase = 32; // function buttons 1-5: kButtonFunctionBase + 0..4
inline constexpr std::uint16_t kButtonRepeat = kButtonFunctionBase + 0; // F1: note repeat on/off
inline constexpr std::uint16_t kButtonPadControl = kButtonFunctionBase + 1; // F2: pad control mode on/off
inline constexpr std::uint16_t kButtonPitch = kButtonFunctionBase + 2;  // F3: hold, then slide to set a pad's pitch
inline constexpr std::uint16_t kButtonEdit = kButtonFunctionBase + 3;     // F4: edit mode on/off
inline constexpr std::uint16_t kButtonSequence = kButtonFunctionBase + 4; // F5: sequence mode on/off

// Encoders (value = steps, +/-)
inline constexpr std::uint16_t kEncoderJog = 0;

// Knobs (value = position 0..1)
inline constexpr std::uint16_t kKnobVolume = 0; // the main output level

// LEDs
inline constexpr std::uint16_t kLedBeat = 0;
inline constexpr std::uint16_t kLedPlay = 1;
inline constexpr std::uint16_t kLedRecord = 2;
inline constexpr std::uint16_t kLedPadBase = 16; // kLedPadBase + pad index

} // namespace totem::app::ids
