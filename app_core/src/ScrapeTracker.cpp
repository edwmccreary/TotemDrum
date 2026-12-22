#include "totem/app/ScrapeTracker.h"

#include <algorithm>
#include <cmath>

namespace totem::app {

namespace {
using Seconds = std::chrono::duration<float>;
} // namespace

void ScrapeTracker::land(float position, Clock::time_point now) noexcept {
    anchor_ = position;
    anchorAt_ = now;
    speed_ = 0.0f;
}

void ScrapeTracker::move(float position, Clock::time_point now) noexcept {
    const float distance = std::abs(position - anchor_);
    if (distance < kJitter)
        return;
    const auto since = now - anchorAt_;
    anchor_ = position;
    anchorAt_ = now;
    if (since > kHold + kFade) { // it was lying still: this is where it starts moving
        speed_ = 0.0f;
        return;
    }
    const float seconds = std::max(Seconds(since).count(), 0.001f);
    const float share = std::min(1.0f, seconds / Seconds(kSmooth).count());
    speed_ += share * (distance / seconds - speed_);
}

float ScrapeTracker::speed(Clock::time_point now) const noexcept {
    const auto since = now - anchorAt_;
    if (since <= kHold)
        return speed_;
    const float left = 1.0f - Seconds(since - kHold).count() / Seconds(kFade).count();
    return speed_ * std::max(0.0f, left);
}

float ScrapeTracker::amount(float speed, float pressure) noexcept {
    if (speed <= kSlowest)
        return 0.0f;
    const float fast = std::min(1.0f, (speed - kSlowest) / (kFastest - kSlowest));
    const float firm = kLightest + (1.0f - kLightest) * std::clamp(pressure, 0.0f, 1.0f);
    return std::pow(fast, 0.75f) * firm;
}

} // namespace totem::app
