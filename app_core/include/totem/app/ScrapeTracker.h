#pragma once

#include <chrono>

namespace totem::app {

// How fast one finger moves along a touch strip, from the positions the strip reports. A finger
// dragged along a pressed pad scrapes it (see the Scrape and Scraper nodes).
//
// A finger lying still jitters by a little; movements smaller than kJitter are not counted, so it
// doesn't scrape. The strip reports a finger only when it moves, so the speed is let go of when no
// movement has come for a while.
class ScrapeTracker {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr float kJitter = 0.004f;    // of the strip: a still finger wanders this much
    static constexpr float kSlowest = 0.3f;     // strip lengths a second: slower doesn't scrape
    static constexpr float kFastest = 4.0f;     // the fastest scrape
    static constexpr float kLightest = 0.5f;    // how much a finger pressing lightly scrapes
    static constexpr auto kSmooth = std::chrono::milliseconds(20); // the speed follows this smoothly
    static constexpr auto kHold = std::chrono::milliseconds(40);   // without movement, kept this long...
    static constexpr auto kFade = std::chrono::milliseconds(40);   // ...then let go of over this

    void land(float position, Clock::time_point now) noexcept;
    void move(float position, Clock::time_point now) noexcept;

    // Strip lengths a second.
    float speed(Clock::time_point now) const noexcept;

    // How much a finger moving at `speed` scrapes, 0 = not at all .. 1 = as fast and firm as it
    // goes. `pressure` is the pad's, 0..1: a finger on the strip touches it even unpressed.
    static float amount(float speed, float pressure) noexcept;

private:
    float anchor_ = 0.0f;           // where it was when last counted
    Clock::time_point anchorAt_{};  // and when
    float speed_ = 0.0f;
};

} // namespace totem::app
