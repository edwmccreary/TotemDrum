#pragma once

#include "totem/app/Canvas.h"
#include "totem/engine/Config.h"
#include "totem/engine/Room.h"

#include <array>
#include <cstdint>
#include <vector>

namespace totem::app {

class DrumMachine;

// The right half of the main screen: the room the pads are heard in (see Room.h), seen from a fixed
// corner, above and behind the listener, and always as large as fits.
//
//   Room         a wireframe box: the walls cool and bright when hard (Tone), warm when soft, more
//                solid the livelier they are (Bounce); a 1 m grid on the floor; its size underneath.
//   Origin       a small cross with its three axes (x red, y green, z blue).
//   Listener     a head with its nose the way it faces, its shadow on the floor.
//   Pads         a numbered dot each in its own colour, a line down to its shadow on the floor. A
//                dot ripples out as its pad sounds. Pads heard dry are listed underneath.
//   Echo paths   for the pad shown on the left: the way its sound goes straight to the listener and
//                off each wall, brighter the louder; at each strike a pulse runs along every path,
//                in slow motion, so the echoes arrive one after another. Through a wall (the pad and
//                the listener on different sides of it): one dashed line.
class RoomVisual {
public:
    // `focus`: the pad whose echo paths are shown; by default the pad the instrument picture shows.
    void draw(Canvas& canvas, const DrumMachine& machine, double seconds, Rect area, int focus = kShownPad);
    static constexpr int kShownPad = -2;

private:
    struct Ripple {
        int pad = 0;
        double at = 0.0;
        float velocity = 0.0f;
    };
    std::array<std::uint32_t, kNumPads> hits_{};
    bool started_ = false;
    std::vector<Ripple> ripples_;
    int focus_ = -1;
    double focusAt_ = -10.0;    // when the pad shown last sounded
    float focusVelocity_ = 0.0f;
};

} // namespace totem::app
