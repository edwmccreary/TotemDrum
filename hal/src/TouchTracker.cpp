#include "totem/hal/TouchTracker.h"

#include <algorithm>
#include <cmath>

namespace totem::hal {

void TouchTracker::update(const StripFrame& frame, std::vector<ControlEvent>& out) {
    const int count = std::clamp(frame.count, 0, kMaxTouchesPerPad);
    std::array<int, kMaxTouchesPerPad> matchOfSlot;
    matchOfSlot.fill(-1);
    std::array<bool, kMaxTouchesPerPad> used{};

    // Pair up the closest finger and reading, then the next closest, and so on.
    for (;;) {
        float best = kMaxJump;
        int bestSlot = -1;
        int bestTouch = -1;
        for (int s = 0; s < kMaxTouchesPerPad; ++s) {
            if (!slots_[s].down || matchOfSlot[s] >= 0)
                continue;
            for (int t = 0; t < count; ++t) {
                const float distance = std::abs(frame.touches[t].position - slots_[s].touch.position);
                if (!used[t] && distance <= best) {
                    best = distance;
                    bestSlot = s;
                    bestTouch = t;
                }
            }
        }
        if (bestSlot < 0)
            break;
        matchOfSlot[bestSlot] = bestTouch;
        used[bestTouch] = true;
    }

    auto emit = [&](ControlType type, int slot) {
        const StripTouch& t = slots_[slot].touch;
        out.push_back({type, pad_, t.position, static_cast<std::uint8_t>(slot), t.size});
    };

    // Lifted fingers first, so their numbers are free for new ones.
    for (int s = 0; s < kMaxTouchesPerPad; ++s) {
        if (!slots_[s].down)
            continue;
        if (matchOfSlot[s] < 0) {
            slots_[s].down = false;
            emit(ControlType::TouchUp, s);
            continue;
        }
        const StripTouch& now = frame.touches[matchOfSlot[s]];
        if (now.position != slots_[s].touch.position || now.size != slots_[s].touch.size) {
            slots_[s].touch = now;
            emit(ControlType::TouchMove, s);
        }
    }
    for (int t = 0; t < count; ++t) {
        if (used[t])
            continue;
        const auto freeSlot = std::find_if(slots_.begin(), slots_.end(), [](const Slot& s) { return !s.down; });
        if (freeSlot == slots_.end())
            break;
        *freeSlot = {true, frame.touches[t]};
        emit(ControlType::TouchDown, static_cast<int>(freeSlot - slots_.begin()));
    }
}

} // namespace totem::hal
