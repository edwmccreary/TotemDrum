// The room the pads are heard in: where things stand, and how a pad sounds from there.

#include "totem/app/ControlIds.h"
#include "totem/app/DrumMachine.h"
#include "totem/app/RoomVisual.h"
#include "totem/engine/Engine.h"
#include "totem/engine/Room.h"
#include "totem/engine/SampleLoader.h"
#include "totem/hal/SimControlSurface.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace totem;

namespace {

constexpr double kRate = 48000.0;
constexpr float kPi = 3.14159265f;

struct Heard {
    std::vector<float> l, r;
};

// What the listener hears of pad 0 sending `input` (left plus right of its centred sound), with
// the room set up by `setUp` first.
template <class SetUp>
Heard hear(SetUp setUp, const std::vector<float>& input, int frames) {
    Room room;
    room.prepare(kRate);
    room.setPadParam(0, PadParam::InRoom, 1.0f);
    setUp(room);
    Heard h{std::vector<float>(static_cast<std::size_t>(frames)), std::vector<float>(static_cast<std::size_t>(frames))};
    for (int done = 0; done < frames; done += Room::kMaxBlock) {
        const int n = std::min(Room::kMaxBlock, frames - done);
        room.clear(n);
        if (float* bus = room.bus(0))
            for (int i = 0; i < n; ++i)
                if (static_cast<std::size_t>(done + i) < input.size())
                    bus[i] = input[static_cast<std::size_t>(done + i)];
        room.process(h.l.data() + done, h.r.data() + done, n);
    }
    return h;
}

std::vector<float> click() { return {1.0f}; }

void place(Room& room, float x, float y, float z) {
    room.setPadParam(0, PadParam::RoomX, x);
    room.setPadParam(0, PadParam::RoomY, y);
    room.setPadParam(0, PadParam::RoomZ, z);
}

// Listener at the origin point (the middle of the floor), 1.2 m up, facing the front wall.
void listenerInTheMiddle(Room& room) {
    room.setParam(RoomParam::ListenerX, 0.0f);
    room.setParam(RoomParam::ListenerY, 0.0f);
    room.setParam(RoomParam::ListenerZ, 1.2f);
}

int firstArrival(const std::vector<float>& x, float threshold = 1e-3f) {
    for (std::size_t i = 0; i < x.size(); ++i)
        if (std::abs(x[i]) > threshold)
            return static_cast<int>(i);
    return -1;
}

float energy(const std::vector<float>& x, int from = 0, int to = -1) {
    if (to < 0)
        to = static_cast<int>(x.size());
    float e = 0.0f;
    for (int i = std::max(from, 0); i < to && i < static_cast<int>(x.size()); ++i)
        e += x[static_cast<std::size_t>(i)] * x[static_cast<std::size_t>(i)];
    return e;
}

// How much of a signal's energy is in its highs: the energy of its differences over its own.
float brightness(const std::vector<float>& x, int from, int to) {
    float d = 0.0f;
    for (int i = std::max(from, 1); i < to && i < static_cast<int>(x.size()); ++i) {
        const float step = x[static_cast<std::size_t>(i)] - x[static_cast<std::size_t>(i - 1)];
        d += step * step;
    }
    return d / std::max(energy(x, from, to), 1e-12f);
}

std::vector<float> sine(float hz, int frames) {
    std::vector<float> x(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i)
        x[static_cast<std::size_t>(i)] = 0.5f * std::sin(2.0f * kPi * hz * static_cast<float>(i) / static_cast<float>(kRate));
    return x;
}

} // namespace

TEST_CASE("Room: points stand relative to the origin, which keeps its place from the middle of the floor") {
    RoomSettings s;
    s.origin = {1.0f, -0.5f, 0.0f};
    s.listener = {0.0f, -1.0f, 1.2f};
    const RoomVec l = room::listenerPlace(s);
    CHECK(l.x == doctest::Approx(1.0f));
    CHECK(l.y == doctest::Approx(-1.5f));
    CHECK(l.z == doctest::Approx(1.2f));
    s.width = 20.0f; // a larger room: the origin stays 1 m right of the middle of the floor
    s.depth = 20.0f;
    CHECK(room::listenerPlace(s).x == doctest::Approx(1.0f));
    CHECK(room::listenerPlace(s).y == doctest::Approx(-1.5f));

    // Outside the walls: kept just inside, unless allowed out.
    s.width = 4.0f;
    PadSettings pad;
    pad.roomX = 5.0f;
    pad.roomY = 0.0f;
    pad.roomZ = 20.0f;
    const RoomVec kept = room::padPlace(s, pad);
    CHECK(kept.x == doctest::Approx(2.0f - room::kInside));
    CHECK(kept.z == doctest::Approx(s.height - room::kInside));
    CHECK(room::inside(s, kept));
    s.allowOutside = true;
    const RoomVec out = room::padPlace(s, pad);
    CHECK(out.x == doctest::Approx(6.0f));
    CHECK_FALSE(room::inside(s, out));

    // Echo paths: straight, and one off each wall, each longer than the straight one.
    s = RoomSettings{};
    std::array<room::Path, 1 + room::kWalls> paths;
    const RoomVec source{1.0f, 1.5f, 1.0f}, listener{0.0f, -1.0f, 1.2f};
    REQUIRE(room::paths(s, source, listener, paths) == 7);
    for (int w = 0; w < room::kWalls; ++w) {
        const room::Path& p = paths[static_cast<std::size_t>(1 + w)];
        CHECK(p.distance > paths[0].distance);
        CHECK(p.gain < paths[0].gain);
        // The bounce point lies on its wall, and going via it is as long as the path.
        const RoomVec b = room::bouncePoint(s, source, listener, w);
        CHECK(length(b - source) + length(listener - b) == doctest::Approx(p.distance).epsilon(0.001));
    }
    CHECK(room::bouncePoint(s, source, listener, 4).z == doctest::Approx(0.0f).epsilon(0.001)); // the floor
    CHECK(room::bouncePoint(s, source, listener, 1).x == doctest::Approx(s.width / 2.0f).epsilon(0.001));

    // Livelier walls ring longer; so does a larger room.
    RoomSettings dead = s, live = s, large = s;
    dead.bounce = 0.1f;
    live.bounce = 0.9f;
    large.width = large.depth = 20.0f;
    large.height = 8.0f;
    CHECK(room::decaySeconds(dead) < room::decaySeconds(s));
    CHECK(room::decaySeconds(s) < room::decaySeconds(live));
    CHECK(room::decaySeconds(s) < room::decaySeconds(large));
    MESSAGE("echo: dead " << room::decaySeconds(dead) << " s, default " << room::decaySeconds(s) << " s, live "
                          << room::decaySeconds(live) << " s, large " << room::decaySeconds(large) << " s");
}

TEST_CASE("Room: a pad is heard as late and as quiet as its distance says") {
    auto at = [](float distance) {
        return hear(
            [&](Room& r) {
                listenerInTheMiddle(r);
                r.setParam(RoomParam::Bounce, 0.0f); // no echoes to confuse it
                place(r, 0.0f, distance, 1.2f);
            },
            click(), 4800);
    };
    const Heard near = at(1.0f), far = at(2.0f);
    const int nearAt = firstArrival(near.l), farAt = firstArrival(far.l);
    CHECK(nearAt == doctest::Approx(1.0 / room::kSpeedOfSound * kRate).epsilon(0.05));
    CHECK(farAt == doctest::Approx(2.0 / room::kSpeedOfSound * kRate).epsilon(0.05));
    // Twice as far: half as loud (straight ahead, so the same in both ears).
    const float nearEnergy = energy(near.l, nearAt - 2, nearAt + 40);
    const float farEnergy = energy(far.l, farAt - 2, farAt + 40);
    CHECK(std::sqrt(nearEnergy / farEnergy) == doctest::Approx(2.0f).epsilon(0.15));
    CHECK(energy(near.l) == doctest::Approx(energy(near.r)).epsilon(0.01));
}

TEST_CASE("Room: a pad to the right is louder on the right, and with headphones reaches the right ear first") {
    for (const bool headphones : {false, true}) {
        INFO("headphones " << headphones);
        const Heard h = hear(
            [&](Room& r) {
                listenerInTheMiddle(r);
                r.setParam(RoomParam::Bounce, 0.0f);
                r.setParam(RoomParam::Headphones, headphones ? 1.0f : 0.0f);
                place(r, 1.5f, 0.0f, 1.2f);
            },
            click(), 4800);
        CHECK(energy(h.r) > 4.0f * energy(h.l));
        const int left = firstArrival(h.l, 1e-4f), right = firstArrival(h.r, 1e-4f);
        if (headphones) {
            // Woodworth: a / c (pi/2 + 1) = 0.66 ms from straight to the side.
            const float lag = static_cast<float>(left - right) / static_cast<float>(kRate) * 1000.0f;
            MESSAGE("the far ear hears it " << lag << " ms later");
            CHECK(lag > 0.5f);
            CHECK(lag < 0.8f);
        } else { // hard right: nothing straight to the left speaker, only the room's reverb later
            CHECK(energy(h.l, right - 2, right + 40) < 1e-4f * energy(h.r, right - 2, right + 40));
        }
    }

    // Turning to face the pad puts it in front: the same in both ears.
    const Heard facing = hear(
        [&](Room& r) {
            listenerInTheMiddle(r);
            r.setParam(RoomParam::Bounce, 0.0f);
            r.setParam(RoomParam::Facing, 90.0f);
            place(r, 1.5f, 0.0f, 1.2f);
        },
        click(), 4800);
    CHECK(energy(facing.l) == doctest::Approx(energy(facing.r)).epsilon(0.02));
}

TEST_CASE("Room: with headphones, a pad behind sounds darker than one in front") {
    auto heard = [](float y) {
        return hear(
            [&](Room& r) {
                listenerInTheMiddle(r);
                r.setParam(RoomParam::Bounce, 0.0f);
                r.setParam(RoomParam::Headphones, 1.0f);
                place(r, 0.0f, y, 1.2f);
            },
            click(), 4800);
    };
    const Heard front = heard(1.5f), behind = heard(-1.5f);
    const int at = firstArrival(front.l);
    MESSAGE("brightness front " << brightness(front.l, at - 4, at + 200) << ", behind " << brightness(behind.l, at - 4, at + 200));
    CHECK(brightness(behind.l, at - 4, at + 200) < 0.7f * brightness(front.l, at - 4, at + 200));
}

TEST_CASE("Room: livelier walls give more echo, softer walls darker echoes") {
    auto heard = [](float bounce, float tone) {
        return hear(
            [&](Room& r) {
                r.setParam(RoomParam::Bounce, bounce);
                r.setParam(RoomParam::Tone, tone);
                place(r, 0.5f, 1.0f, 1.0f);
            },
            click(), 48000);
    };
    const Heard dead = heard(0.05f, 0.5f), live = heard(0.9f, 0.5f), dark = heard(0.9f, 0.0f), bright = heard(0.9f, 1.0f);
    // After the straight sound: echoes and reverb.
    const int direct = firstArrival(dead.l);
    const int after = direct + 120;
    const float deadTail = energy(dead.l, after) / energy(dead.l, 0, after);
    const float liveTail = energy(live.l, after) / energy(live.l, 0, after);
    MESSAGE("echo energy / straight: dead " << deadTail << ", live " << liveTail);
    CHECK(liveTail > 5.0f * deadTail);
    CHECK(liveTail > 0.3f);
    CHECK(brightness(dark.l, after, 48000) < 0.5f * brightness(bright.l, after, 48000));
    // Still there half a second later in the live room, gone in the dead one.
    CHECK(energy(live.l, 24000, 26400) > 100.0f * energy(dead.l, 24000, 26400));

    // It never runs away: the liveliest, smallest room still dies away.
    const Heard ringing = hear(
        [&](Room& r) {
            r.setParam(RoomParam::Bounce, 1.0f);
            r.setParam(RoomParam::Tone, 1.0f);
            r.setParam(RoomParam::Width, 2.0f);
            r.setParam(RoomParam::Depth, 2.0f);
            r.setParam(RoomParam::Height, 2.0f);
            place(r, 0.3f, 0.3f, 1.0f);
        },
        sine(300.0f, 4800), 5 * 48000);
    float peak = 0.0f;
    for (const float x : ringing.l) {
        REQUIRE(std::isfinite(x));
        peak = std::max(peak, std::abs(x));
    }
    CHECK(peak < 4.0f);
    CHECK(energy(ringing.l, 4 * 48000) < 1e-6f * energy(ringing.l, 0, 48000));
}

TEST_CASE("Room: through a wall a pad is quieter and muffled, and without the room's echoes") {
    auto heard = [](bool allowOutside) {
        return hear(
            [&](Room& r) {
                listenerInTheMiddle(r);
                r.setParam(RoomParam::AllowOutside, allowOutside ? 1.0f : 0.0f);
                r.setParam(RoomParam::Width, 4.0f);
                place(r, 3.5f, 0.0f, 1.2f); // 1.5 m beyond the right wall
            },
            click(), 24000);
    };
    const Heard inside = heard(false), outside = heard(true);
    // Kept inside: at the wall, 1.9 m away. Outside: 3.5 m away, through the wall.
    CHECK(firstArrival(inside.r) == doctest::Approx(1.9 / room::kSpeedOfSound * kRate).epsilon(0.05));
    CHECK(firstArrival(outside.r, 1e-4f) == doctest::Approx(3.5 / room::kSpeedOfSound * kRate).epsilon(0.05));
    CHECK(energy(outside.r) < 0.1f * energy(inside.r));
    const int at = firstArrival(outside.r, 1e-4f);
    CHECK(brightness(outside.r, at, at + 400) < 0.2f * brightness(inside.r, firstArrival(inside.r), firstArrival(inside.r) + 400));
}

TEST_CASE("Room: moving a pad glides instead of clicking, and moving the origin moves everything") {
    // A steady tone while the pad jumps 3 m: no jump bigger than the tone's own steps.
    Room room;
    room.prepare(kRate);
    room.setPadParam(0, PadParam::InRoom, 1.0f);
    room.setParam(RoomParam::Bounce, 0.0f);
    place(room, 0.0f, 1.0f, 1.2f);
    const std::vector<float> tone = sine(200.0f, 48000);
    std::vector<float> l(48000), r(48000);
    for (int done = 0; done < 48000; done += Room::kMaxBlock) {
        if (done == 12000)
            place(room, 2.0f, 3.0f, 1.2f);
        room.clear(Room::kMaxBlock);
        std::copy_n(tone.begin() + done, std::min(Room::kMaxBlock, 48000 - done), room.bus(0));
        room.process(l.data() + done, r.data() + done, std::min(Room::kMaxBlock, 48000 - done));
    }
    float steady = 0.0f, moving = 0.0f;
    for (int i = 2000; i < 11000; ++i)
        steady = std::max(steady, std::abs(l[static_cast<std::size_t>(i)] - l[static_cast<std::size_t>(i - 1)]));
    for (int i = 12000; i < 48000; ++i)
        moving = std::max(moving, std::abs(l[static_cast<std::size_t>(i)] - l[static_cast<std::size_t>(i - 1)]));
    CHECK(moving < 1.5f * steady);

    // The origin moves the listener and the pad together: the straight path stays as it was.
    auto arrival = [](float originX) {
        return firstArrival(hear(
                                [&](Room& r) {
                                    r.setParam(RoomParam::Bounce, 0.0f);
                                    r.setParam(RoomParam::OriginX, originX);
                                    place(r, 0.5f, 1.5f, 1.0f);
                                },
                                click(), 4800)
                                .l);
    };
    CHECK(arrival(0.0f) == arrival(1.5f));
}

TEST_CASE("Engine: a dry pad keeps its pan, a pad in the room goes through it") {
    Engine engine;
    engine.prepare(kRate);
    auto sample = makeSample("click", 48000, 1, 1);
    sample->data[0] = 1.0f;
    auto push = [&](const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); };
    push(cmd::assignSample(0, sample.get()));
    push(cmd::setPadParam(0, PadParam::Pan, -1.0f));
    std::vector<float> l(4800), r(4800);

    push(cmd::noteOn(0, 1.0f)); // dry, hard left: at once, left only
    engine.process(l.data(), r.data(), 4800);
    CHECK(l[0] == doctest::Approx(1.0f));
    CHECK(r[0] == doctest::Approx(0.0f).epsilon(1e-6));

    push(cmd::setPadParam(0, PadParam::InRoom, 1.0f)); // in the room, 2 m to the right of the listener
    push(cmd::setRoomParam(RoomParam::Bounce, 0.0f));
    push(cmd::setPadParam(0, PadParam::RoomX, 2.0f));
    push(cmd::setPadParam(0, PadParam::RoomY, -1.0f));
    push(cmd::setPadParam(0, PadParam::RoomZ, 1.2f));
    push(cmd::noteOn(0, 1.0f));
    std::fill(l.begin(), l.end(), 0.0f);
    std::fill(r.begin(), r.end(), 0.0f);
    engine.process(l.data(), r.data(), 4800);
    CHECK(l[0] == 0.0f); // not yet: it is 2 m away
    CHECK(firstArrival(r) == doctest::Approx(2.0 / room::kSpeedOfSound * kRate).epsilon(0.05));
    CHECK(energy(r) > 4.0f * energy(l)); // and on the right, whatever its Pan says
}

TEST_CASE("Engine: pinned, the picture shows that pad, whatever is struck") {
    Engine engine;
    engine.prepare(kRate);
    auto sample = makeSample("click", 48000, 1, 100);
    for (int pad = 0; pad < 3; ++pad)
        REQUIRE(engine.pushCommand(CommandSource::Control, cmd::assignSample(pad, sample.get())));
    std::vector<float> l(512), r(512);
    InstrumentView view;
    auto shown = [&] {
        engine.process(l.data(), r.data(), 512);
        engine.readInstrumentView(view);
        return view.pad;
    };
    REQUIRE(engine.pushCommand(CommandSource::Control, cmd::noteOn(1, 1.0f)));
    CHECK(shown() == 1);
    REQUIRE(engine.pushCommand(CommandSource::Control, cmd::pinView(2, true)));
    CHECK(shown() == 2);
    REQUIRE(engine.pushCommand(CommandSource::Control, cmd::noteOn(0, 1.0f)));
    CHECK(shown() == 2);
    REQUIRE(engine.pushCommand(CommandSource::Control, cmd::pinView(2, false)));
    REQUIRE(engine.pushCommand(CommandSource::Control, cmd::noteOn(0, 1.0f)));
    CHECK(shown() == 0);
}

TEST_CASE("Drum machine: every pad starts in the room; the screen is split; edit mode shows the pad edited") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    for (int pad = 0; pad < kNumPads; ++pad) {
        const PadSettings& s = machine.padSettings(pad);
        CHECK(s.inRoom);
        // In front of the listener, 2 m away.
        const RoomVec p{s.roomX, s.roomY, 0.0f};
        const RoomVec l{machine.roomSettings().listener.x, machine.roomSettings().listener.y, 0.0f};
        CHECK(length(p - l) == doctest::Approx(2.0f).epsilon(0.03));
        CHECK(s.roomY > machine.roomSettings().listener.y);
    }
    app::ScreenView view = machine.screen();
    CHECK(view.instrument);
    CHECK(view.room);
    machine.setFunctionMode(app::FunctionMode::Edit);
    machine.selectEditPad(3);
    view = machine.screen();
    CHECK(view.instrument);
    CHECK_FALSE(view.room);
    CHECK(view.grid);

    machine.setRoomParam(RoomParam::Width, 12.0f);
    CHECK(machine.roomSettings().width == 12.0f);
    machine.setRoomParam(RoomParam::Width, 100.0f); // kept to its range
    CHECK(machine.roomSettings().width == roomParamRange(RoomParam::Width).max);
    machine.setListening(app::Listening::Headphones);
    CHECK(machine.roomSettings().headphones);
    machine.setListening(app::Listening::Speakers);
    CHECK_FALSE(machine.roomSettings().headphones);
}

namespace {
struct CountingCanvas final : app::Canvas {
    int lines = 0, shapes = 0;
    float left = 1e9f, right = -1e9f;
    void seen(app::Vec2 p) {
        left = std::min(left, p.x);
        right = std::max(right, p.x);
    }
    void line(app::Vec2 a, app::Vec2 b, app::Colour, float) override {
        ++lines;
        seen(a);
        seen(b);
    }
    void polyline(std::span<const app::Vec2> points, app::Colour, float, bool) override {
        ++shapes;
        for (const auto& p : points)
            seen(p);
    }
    void fill(std::span<const app::Vec2>, app::Colour) override { ++shapes; }
    void circle(app::Vec2 c, float, app::Colour, float) override {
        ++shapes;
        seen(c);
    }
    void disc(app::Vec2 c, float, app::Colour) override {
        ++shapes;
        seen(c);
    }
    void mesh(std::span<const app::Vec2>, std::span<const app::Colour>, std::span<const std::uint16_t>) override { ++shapes; }
    void text(app::Vec2, float, app::Colour, const char*) override { ++shapes; }
};
} // namespace

TEST_CASE("Room view: the box and its points fit the right half, also with a pad far outside") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    app::RoomVisual visual;
    const app::Rect right{400.0f, 0.0f, 400.0f, 480.0f};
    CountingCanvas quiet;
    visual.draw(quiet, machine, 1.0, right);
    CHECK(quiet.lines > 12);  // the box's edges and the floor grid
    CHECK(quiet.shapes > 10); // the pads, the listener, the origin
    CHECK(quiet.left >= right.x);
    CHECK(quiet.right <= right.x + right.w);

    // With a pad outside (allowed) the view widens to show it, still inside the half.
    machine.setRoomParam(RoomParam::AllowOutside, 1.0f);
    machine.setPadParam(0, PadParam::RoomX, -15.0f);
    CountingCanvas wide;
    visual.draw(wide, machine, 1.1, right);
    CHECK(wide.left >= right.x);
    CHECK(wide.right <= right.x + right.w);
}

TEST_CASE("Drum machine: the volume knob sets the main volume along an audio taper") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    CHECK(machine.volume() == 1.0f);
    surface.inject({hal::ControlType::Knob, app::ids::kKnobVolume, 0.5f});
    machine.update();
    CHECK(machine.volume() == 0.5f);
    CHECK(app::volumeGain(0.5f) == doctest::Approx(0.125f)); // -18 dB half way
    CHECK(app::volumeGain(1.0f) == 1.0f);
    CHECK(app::volumeGain(0.0f) == 0.0f);
    surface.inject({hal::ControlType::Knob, app::ids::kKnobVolume, 2.0f}); // kept to its range
    machine.update();
    CHECK(machine.volume() == 1.0f);
}
