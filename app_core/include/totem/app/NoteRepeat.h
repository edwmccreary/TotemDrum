#pragma once

#include "totem/engine/Config.h"

namespace totem::app {

// The touch strip is divided into 3 regions that set how fast a held pad repeats.
inline constexpr int kRepeatEighth = kInternalPpqn / 2;       // bottom
inline constexpr int kRepeatSixteenth = kInternalPpqn / 4;    // middle
inline constexpr int kRepeatThirtySecond = kInternalPpqn / 8; // top

// Ticks between repeats for a finger at `position` (0 = bottom, 1 = top). `current` is the
// interval now in use (0 = none): the finger must go slightly past a border to leave its region,
// so one resting on a border doesn't flicker between two speeds.
inline int repeatTicksAt(float position, int current) {
    constexpr float kMargin = 0.02f;
    const float lower = 1.0f / 3.0f + (current == kRepeatEighth ? kMargin : current != 0 ? -kMargin : 0.0f);
    const float upper = 2.0f / 3.0f + (current == kRepeatThirtySecond ? -kMargin : current != 0 ? kMargin : 0.0f);
    if (position < lower)
        return kRepeatEighth;
    return position < upper ? kRepeatSixteenth : kRepeatThirtySecond;
}

} // namespace totem::app
