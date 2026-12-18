#pragma once

#include "totem/hal/ControlSurface.h"
#include "totem/hal/PanelLayout.h"

#include <array>
#include <cstdint>
#include <vector>

namespace totem::hal {

// One reading of a touch strip: where each finger is, in no guaranteed order.
struct StripTouch {
    float position = 0.0f; // along the strip: 0 = bottom, 1 = top
    float size = 0.0f;     // contact size, 0..1 (how much of the strip the finger covers)
};

struct StripFrame {
    std::array<StripTouch, kMaxTouchesPerPad> touches{};
    int count = 0;
};

// Turns the readings of one touch strip into TouchDown / TouchMove / TouchUp events.
// The sensor doesn't say which finger is which, so each finger is matched to the closest one in
// the previous reading. That keeps its touch number the same for as long as it stays down.
class TouchTracker {
public:
    // A finger can't move further than this between two readings (a few milliseconds apart), so
    // a bigger jump is one finger lifting and another landing.
    static constexpr float kMaxJump = 0.25f;

    explicit TouchTracker(int pad = 0) : pad_(static_cast<std::uint16_t>(pad)) {}

    void update(const StripFrame& frame, std::vector<ControlEvent>& out);

private:
    struct Slot {
        bool down = false;
        StripTouch touch;
    };

    std::uint16_t pad_;
    std::array<Slot, kMaxTouchesPerPad> slots_{};
};

} // namespace totem::hal
