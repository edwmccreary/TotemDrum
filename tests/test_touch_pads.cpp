#include "totem/app/ControlIds.h"
#include "totem/app/DrumMachine.h"
#include "totem/hal/SimControlSurface.h"
#include "totem/hal/TouchTracker.h"
#include "totem/hal/TrillBarArray.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <map>
#include <vector>

using namespace totem;
using namespace totem::hal;

namespace {

StripFrame fingers(std::initializer_list<StripTouch> touches) {
    StripFrame f;
    for (const StripTouch& t : touches)
        f.touches[f.count++] = t;
    return f;
}

std::array<std::uint8_t, 20> payload(std::initializer_list<std::pair<int, int>> touches) {
    std::array<std::uint8_t, 20> p;
    p.fill(0xFF);
    std::size_t i = 0;
    for (auto [position, size] : touches) {
        p[i * 2] = static_cast<std::uint8_t>(position >> 8);
        p[i * 2 + 1] = static_cast<std::uint8_t>(position & 0xFF);
        p[10 + i * 2] = static_cast<std::uint8_t>(size >> 8);
        p[10 + i * 2 + 1] = static_cast<std::uint8_t>(size & 0xFF);
        ++i;
    }
    return p;
}

// Behaves like the sensors described in the Trill datasheet.
struct FakeTrillBus final : I2cBus {
    struct Sensor {
        std::array<std::uint8_t, 24> memory{};
        std::size_t offset = 0;
        std::uint8_t type = 1;
        std::uint8_t firmware = 3;
        std::uint8_t commands = 0;
        std::map<int, std::vector<std::uint8_t>> received; // command -> its arguments
        bool answering = true;

        void scan(std::initializer_list<std::pair<int, int>> touches) {
            const auto p = payload(touches);
            std::copy(p.begin(), p.end(), memory.begin() + 4);
            const int frame = (memory[3] + 1) & 0x3F;
            memory[3] = static_cast<std::uint8_t>((memory[3] & 0x80) | (touches.size() ? 0x40 : 0) | frame);
        }
        void restart() {
            memory.fill(0);
            offset = 0;
            commands = 0;
            received.clear();
        }
    };
    std::map<int, Sensor> sensors;

    bool write(std::uint8_t address, std::span<const std::uint8_t> data) override {
        const auto it = sensors.find(address);
        if (it == sensors.end() || !it->second.answering)
            return false;
        Sensor& s = it->second;
        s.offset = data[0];
        if (data.size() < 2)
            return true;
        const std::uint8_t code = data[1];
        if (code == 12) {
            s.restart();
            return true;
        }
        s.received[code].assign(data.begin() + 2, data.end());
        ++s.commands;
        s.memory[0] = 254;
        s.memory[1] = code == 255 ? s.type : code;
        s.memory[2] = code == 255 ? s.firmware : s.commands;
        if (code == 255)
            s.memory[3] |= 0x80;
        return true;
    }
    bool read(std::uint8_t address, std::span<std::uint8_t> data) override {
        const auto it = sensors.find(address);
        if (it == sensors.end() || !it->second.answering)
            return false;
        const Sensor& s = it->second;
        std::copy_n(s.memory.begin() + static_cast<std::ptrdiff_t>(s.offset), data.size(), data.begin());
        return true;
    }
    void wait(std::chrono::microseconds) override {}
};

} // namespace

TEST_CASE("Touch tracker: a finger keeps its number while others come and go") {
    TouchTracker tracker(3);
    std::vector<ControlEvent> out;
    tracker.update(fingers({{0.8f, 0.3f}}), out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].type == ControlType::TouchDown);
    CHECK(out[0].id == 3);
    CHECK(out[0].touch == 0);
    CHECK(out[0].value == 0.8f);
    CHECK(out[0].size == 0.3f);

    // A second finger lands below; the sensor now lists it first.
    out.clear();
    tracker.update(fingers({{0.2f, 0.3f}, {0.78f, 0.3f}}), out);
    REQUIRE(out.size() == 2);
    CHECK(out[0].type == ControlType::TouchMove);
    CHECK(out[0].touch == 0);
    CHECK(out[0].value == 0.78f);
    CHECK(out[1].type == ControlType::TouchDown);
    CHECK(out[1].touch == 1);

    // The first finger lifts; the second keeps number 1.
    out.clear();
    tracker.update(fingers({{0.2f, 0.3f}}), out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].type == ControlType::TouchUp);
    CHECK(out[0].touch == 0);
    CHECK(out[0].value == 0.78f);

    out.clear();
    tracker.update(fingers({{0.2f, 0.3f}}), out);
    CHECK(out.empty()); // nothing changed
}

TEST_CASE("Touch tracker: five fingers, and a jump is a new touch") {
    TouchTracker tracker;
    std::vector<ControlEvent> out;
    tracker.update(fingers({{0.1f, 0.1f}, {0.3f, 0.1f}, {0.5f, 0.1f}, {0.7f, 0.1f}, {0.9f, 0.1f}}), out);
    CHECK(out.size() == 5);
    out.clear();
    tracker.update({}, out);
    CHECK(out.size() == 5);

    out.clear();
    tracker.update(fingers({{0.1f, 0.1f}}), out);
    tracker.update(fingers({{0.9f, 0.1f}}), out);
    REQUIRE(out.size() == 3);
    CHECK(out[1].type == ControlType::TouchUp);
    CHECK(out[2].type == ControlType::TouchDown);
}

TEST_CASE("Trill Bar: decodes the datasheet's payload layout") {
    const auto p = payload({{0, 4566}, {1600, 2283}, {3200, 0}});
    const StripFrame f = TrillBar::decode(p, 12);
    REQUIRE(f.count == 3);
    CHECK(f.touches[0].position == 0.0f);
    CHECK(f.touches[0].size == doctest::Approx(1.0));
    CHECK(f.touches[1].position == doctest::Approx(0.5));
    CHECK(f.touches[1].size == doctest::Approx(0.5));
    CHECK(f.touches[2].position == doctest::Approx(1.0));
    CHECK(TrillBar::decode(payload({}), 12).count == 0);
    CHECK(TrillBar::decode(payload({{1, 1}, {2, 1}, {3, 1}, {4, 1}, {5, 1}}), 12).count == 5);
    CHECK(TrillBar::scanTime(12) == std::chrono::microseconds(5330));
}

TEST_CASE("Trill Bar: setup configures the sensor and rejects the wrong device") {
    FakeTrillBus bus;
    TrillBar bar(bus, 0x20, {});
    std::string error;
    CHECK_FALSE(bar.setup(error));
    CHECK(error.find("0x20") != std::string::npos);

    auto& sensor = bus.sensors[0x20];
    CHECK(bar.setup(error));
    using Bytes = std::vector<std::uint8_t>;
    CHECK(sensor.received[1] == Bytes{0});      // centroid mode
    CHECK(sensor.received[2] == Bytes{0, 12});  // ultra fast, 12 bits
    CHECK(sensor.received[3] == Bytes{2});      // prescaler
    CHECK(sensor.received[4] == Bytes{40});     // noise threshold
    CHECK(sensor.received.count(6) == 1);       // baseline measured
    CHECK(sensor.received[15] == Bytes{1});     // scan on every read
    CHECK(sensor.offset == 3);                  // reads start at the status byte

    sensor.type = 2; // a Trill Square
    CHECK_FALSE(bar.setup(error));
    sensor.type = 1;
    sensor.firmware = 2;
    CHECK_FALSE(bar.setup(error));
}

TEST_CASE("Trill Bar array: touches, duplicate frames, lost and restarted sensors") {
    FakeTrillBus bus;
    TrillBarArray::Config config;
    for (const std::uint8_t a : config.addresses)
        bus.sensors[a];
    bus.sensors.erase(0x27); // pad 8 isn't connected
    TrillBarArray strips(bus, config);
    auto now = TrillBarArray::Clock::time_point{};
    strips.start(now);
    CHECK(strips.size() == 8);
    CHECK(strips.connected(0));
    CHECK_FALSE(strips.connected(7));

    std::vector<ControlEvent> out;
    strips.poll(now, out);
    CHECK(out.empty()); // whatever was in the sensors before their first scan is ignored

    auto& second = bus.sensors[0x21];
    second.scan({{1600, 1000}});
    strips.poll(now, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].type == ControlType::TouchDown);
    CHECK(out[0].id == 1);
    CHECK(out[0].value == doctest::Approx(0.5));

    // Every possible frame number works, including 62 (status byte 254 with a finger down).
    out.clear();
    for (int i = 0; i < 130; ++i) {
        second.scan({{1600, 1000}});
        strips.poll(now, out);
    }
    CHECK(out.empty());
    CHECK(second.commands == 9); // setup ran only once

    // A single failed read is ignored; several in a row lift the finger.
    second.answering = false;
    strips.poll(now, out);
    CHECK(out.empty());
    for (int i = 0; i < TrillBarArray::kMaxErrors; ++i)
        strips.poll(now, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].type == ControlType::TouchUp);
    CHECK_FALSE(strips.connected(1));

    // It is found again when it comes back, and so is the bar that was missing at the start.
    second.answering = true;
    bus.sensors[0x27];
    now += TrillBarArray::kRetryInterval;
    strips.poll(now, out);
    CHECK(strips.connected(1));
    CHECK(strips.connected(7));

    // A sensor that restarts by itself is configured again, without a stuck finger.
    strips.poll(now, out);
    second.scan({{800, 1000}});
    strips.poll(now, out);
    out.clear();
    second.restart();
    strips.poll(now, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].type == ControlType::TouchUp);
    CHECK(second.received.count(2) == 1);
    CHECK(strips.connected(1));
}

TEST_CASE("Drum machine follows the simulated touch pads") {
    SimControlSurface surface;
    app::DrumMachine machine(surface);

    surface.setStrip(2, fingers({{0.25f, 0.3f}, {0.75f, 0.4f}}));
    surface.inject({ControlType::PadStrike, 2, 1.0f});
    surface.inject({ControlType::PadPressure, 2, 0.6f});
    surface.inject({ControlType::PadSide, 2, -0.5f});
    surface.inject({ControlType::Button, app::ids::kButtonPadBase, 1.0f}); // unassigned: no effect
    surface.inject({ControlType::PadStrike, 8, 1.0f});                    // there is no ninth touch pad
    machine.update();
    const auto& pad = machine.touchPad(2);
    CHECK(pad.held);
    CHECK(pad.velocity == 1.0f);
    CHECK(pad.pressure == 0.6f);
    CHECK(pad.side == -0.5f);
    CHECK(pad.touches[0].down);
    CHECK(pad.touches[1].position == 0.75f);
    CHECK_FALSE(pad.touches[2].down);

    surface.setStrip(2, {});
    surface.inject({ControlType::PadRelease, 2, 0.0f});
    surface.inject({ControlType::PadSide, 2, 0.0f});
    machine.update();
    CHECK_FALSE(pad.held);
    CHECK(pad.pressure == 0.0f);
    CHECK(pad.side == 0.0f);
    CHECK_FALSE(pad.touches[0].down);
}
