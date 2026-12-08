#pragma once

#include <cstdint>

// Logical IDs for front-panel controls and LEDs. Both the simulated and real control
// surfaces report/accept these, so app logic never depends on physical wiring.
// Placeholder set: extend as the panel design is finalised.
namespace totem::app::ids {

// Buttons
inline constexpr std::uint16_t kButtonPlay = 0;
inline constexpr std::uint16_t kButtonStop = 1;

// LEDs
inline constexpr std::uint16_t kLedBeat = 0;
inline constexpr std::uint16_t kLedPadBase = 16; // kLedPadBase + pad index

} // namespace totem::app::ids
