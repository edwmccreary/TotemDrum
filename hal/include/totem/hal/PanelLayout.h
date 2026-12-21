#pragma once

// What is on the drum machine's front panel, top to bottom:
//   7" touch display, 800x480 (Adafruit 2354; its touch layer follows one finger at a time)
//   8 touch pads in a row   (a vertical Trill Bar touch strip on a pad that senses strikes,
//                            pressure, and side-to-side motion; a spring re-centres it)
//   8 pad buttons           (one directly below each touch pad)
//   5 function buttons      (bottom centre)
//   1 volume knob           (the main output level; a potentiometer, read as 0..1)
namespace totem::hal {

inline constexpr int kDisplayWidth = 800;
inline constexpr int kDisplayHeight = 480;

inline constexpr int kNumTouchPads = 8;
inline constexpr int kNumPadButtons = 8;
inline constexpr int kNumFunctionButtons = 5;
inline constexpr int kNumKnobs = 1;

inline constexpr int kMaxTouchesPerPad = 5; // the Trill Bar's limit

} // namespace totem::hal
