#pragma once

#include "totem/hal/ControlSurface.h"

#include <array>
#include <mutex>

namespace totem::hal {

// A control surface with no hardware behind it. The test app's GUI (or a console) injects
// events and reads back LED states to draw them. inject() and led() are thread-safe.
class SimControlSurface final : public ControlSurface {
public:
    static constexpr std::size_t kMaxLeds = 128;

    std::string name() const override { return "Simulated control surface"; }
    void poll(std::vector<ControlEvent>& out) override;
    void setLed(std::uint16_t id, Rgb colour) override;

    void inject(const ControlEvent& event);
    Rgb led(std::uint16_t id) const;

private:
    mutable std::mutex mutex_;
    std::vector<ControlEvent> pending_;
    std::array<Rgb, kMaxLeds> leds_{};
};

} // namespace totem::hal
