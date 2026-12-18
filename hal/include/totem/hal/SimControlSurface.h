#pragma once

#include "totem/hal/ControlSurface.h"
#include "totem/hal/PanelLayout.h"
#include "totem/hal/TouchTracker.h"

#include <array>
#include <mutex>

namespace totem::hal {

// A control surface with no hardware behind it. The test app's GUI (or a console) injects
// events and reads back LED states to draw them. All methods are thread-safe.
class SimControlSurface final : public ControlSurface {
public:
    static constexpr std::size_t kMaxLeds = 128;

    std::string name() const override { return "Simulated control surface"; }
    void poll(std::vector<ControlEvent>& out) override;
    void setLed(std::uint16_t id, Rgb colour) override;

    SimControlSurface();

    void inject(const ControlEvent& event);
    // Sets the fingers on a touch pad's strip, as a reading from the real sensor would. It goes
    // through the same finger tracking as the hardware.
    void setStrip(int pad, const StripFrame& frame);
    Rgb led(std::uint16_t id) const;

private:
    mutable std::mutex mutex_;
    std::vector<ControlEvent> pending_;
    std::array<TouchTracker, kNumTouchPads> trackers_;
    std::array<Rgb, kMaxLeds> leds_{};
};

} // namespace totem::hal
