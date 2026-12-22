// The live picture of the instrument: how the engine describes it, and how the main screen draws it.

#include "totem/app/DrumMachine.h"
#include "totem/app/InstrumentVisual.h"
#include "totem/engine/Engine.h"
#include "totem/engine/TripleBuffer.h"
#include "totem/engine/synth/SynthPatch.h"
#include "totem/engine/synth/SynthProgram.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace totem;

namespace {

constexpr double kRate = 48000.0;

std::unique_ptr<SynthProgram> compiled(const SynthPatch& patch) {
    std::string error;
    auto program = compilePatch(patch, error);
    INFO(error);
    REQUIRE(program != nullptr);
    program->prepare(kRate);
    return program;
}

// Remembers what was drawn.
struct RecordingCanvas final : app::Canvas {
    struct Mesh {
        std::vector<app::Vec2> points;
        std::vector<app::Colour> colours;
    };
    std::vector<Mesh> meshes;
    int shapes = 0;
    bool indicesOk = true;
    // Smallest y of a line in the column on the right of the instrument picture (the left half of
    // the screen, 400 wide: the column is its right 38 %).
    float highestLineOnTheRight = 1e9f;

    void line(app::Vec2 a, app::Vec2 b, app::Colour, float) override {
        ++shapes;
        for (const app::Vec2 p : {a, b})
            if (p.x >= 250.0f && p.x <= 400.0f)
                highestLineOnTheRight = std::min(highestLineOnTheRight, p.y);
    }
    void polyline(std::span<const app::Vec2>, app::Colour, float, bool) override { ++shapes; }
    void fill(std::span<const app::Vec2>, app::Colour) override { ++shapes; }
    void circle(app::Vec2, float, app::Colour, float) override { ++shapes; }
    int discs = 0;
    void disc(app::Vec2, float, app::Colour) override {
        ++shapes;
        ++discs;
    }
    void mesh(std::span<const app::Vec2> points, std::span<const app::Colour> colours,
              std::span<const std::uint16_t> triangles) override {
        ++shapes;
        for (const std::uint16_t i : triangles)
            indicesOk = indicesOk && i < points.size();
        meshes.push_back({{points.begin(), points.end()}, {colours.begin(), colours.end()}});
    }
    void text(app::Vec2, float, app::Colour, const char*) override { ++shapes; }

    const Mesh& largest() const {
        return *std::max_element(meshes.begin(), meshes.end(),
                                 [](const Mesh& a, const Mesh& b) { return a.points.size() < b.points.size(); });
    }
};

} // namespace

TEST_CASE("TripleBuffer hands over the newest version and skips the rest") {
    TripleBuffer<int> buffer;
    int out = -1;
    CHECK_FALSE(buffer.read(out));
    buffer.back() = 1;
    buffer.publish();
    buffer.back() = 2;
    buffer.publish();
    REQUIRE(buffer.read(out));
    CHECK(out == 2);
    CHECK_FALSE(buffer.read(out)); // nothing newer
    buffer.back() = 3;
    buffer.publish();
    REQUIRE(buffer.read(out));
    CHECK(out == 3);
}

TEST_CASE("TripleBuffer between two threads: never older, never torn") {
    struct Pair {
        int a = 0, b = 0;
    };
    TripleBuffer<Pair> buffer;
    constexpr int kCount = 200000;
    std::thread writer([&] {
        for (int i = 1; i <= kCount; ++i) {
            buffer.back() = {i, -i};
            buffer.publish();
        }
    });
    Pair out;
    int last = 0;
    bool ok = true;
    while (last < kCount) {
        if (buffer.read(out)) {
            ok = ok && out.a >= last && out.b == -out.a;
            last = out.a;
        }
    }
    writer.join();
    CHECK(ok);
}

TEST_CASE("Engine describes the pad struck last") {
    Engine engine;
    engine.prepare(kRate);
    auto program = compiled(makeMarimba());
    std::vector<float> l(480), r(480);
    auto send = [&](const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); };
    InstrumentView view;
    engine.process(l.data(), r.data(), 480);
    REQUIRE(engine.readInstrumentView(view));
    CHECK(view.pad == -1);

    send(cmd::setPadProgram(2, program.get()));
    send(cmd::noteOn(2, 0.8f));
    for (int i = 0; i < 3; ++i)
        engine.process(l.data(), r.data(), 480);
    REQUIRE(engine.readInstrumentView(view));
    CHECK(view.pad == 2);
    CHECK(view.hits == 1);
    CHECK(view.velocity == doctest::Approx(0.8f));
    REQUIRE(view.synth);
    REQUIRE(view.bodyCount == 1);
    const BodyView& bar = view.bodies[0];
    CHECK(bar.type == NodeType::Bar);
    CHECK(bar.modes == 8);
    CHECK(bar.amplitude[0] > 0.0f);
    CHECK(bar.ratio[1] == doctest::Approx(4.0f).epsilon(0.01)); // tuned like a marimba
    CHECK(bar.pitch == doctest::Approx(261.63f).epsilon(0.01));
    int strikers = 0;
    for (int i = 0; i < view.nodeCount; ++i) {
        const NodeView& n = view.nodes[static_cast<std::size_t>(i)];
        if (n.type == NodeType::Striker) {
            ++strikers;
            CHECK(n.strikes == 1);
            CHECK(n.touches == bar.id);
        }
        if (n.type == NodeType::Output)
            CHECK(n.level > 0.0f);
    }
    CHECK(strikers == 1);
    CHECK_FALSE(engine.readInstrumentView(view)); // nothing newer yet

    send(cmd::noteOn(5, 1.0f)); // no sample, no instrument: still the pad struck last
    send(cmd::setPadProgram(2, nullptr));
    engine.process(l.data(), r.data(), 480);
    program.reset();
    REQUIRE(engine.readInstrumentView(view));
    CHECK(view.pad == 5);
    CHECK_FALSE(view.synth);
    CHECK(view.nodeCount == 0);
}

TEST_CASE("Main screen: the strike lights up the head where it landed, then dies away") {
    auto program = compiled(makeHandDrum());
    program->watch(true);
    SynthProgram::RenderParams params;
    params.controls.position = 0.2f; // below the centre: the strip runs up the screen
    std::vector<float> l(800), r(800);
    app::InstrumentVisual visual;
    InstrumentView view;
    view.pad = 0;
    view.synth = true;

    auto frame = [&](double seconds) {
        program->render(params, l.data(), r.data(), 800); // 1/60 s
        program->fillView(view);
        RecordingCanvas canvas;
        visual.draw(canvas, view, nullptr, seconds);
        return canvas;
    };
    const RecordingCanvas before = frame(1.0);
    program->strike(1.0f);
    view.hits = 1;
    const RecordingCanvas struck = frame(1.0 + 1.0 / 60.0);
    CHECK(struck.shapes > before.shapes + 3); // the striker, its flash and trail

    CHECK(struck.indicesOk);

    // Brightest where it landed: the middle of the brightest part.
    const auto& head = struck.largest();
    REQUIRE(head.points.size() > 1000);
    const app::Vec2 centre = head.points[0];
    auto light = [](const app::Colour& c) { return c.r + c.g + c.b; };
    float most = 0.0f;
    for (const auto& c : head.colours)
        most = std::max(most, light(c));
    CHECK(most > 2.0f);
    app::Vec2 middle;
    int count = 0;
    for (std::size_t i = 0; i < head.points.size(); ++i)
        if (light(head.colours[i]) > 0.95f * most) {
            middle = middle + head.points[i];
            ++count;
        }
    middle = middle * (1.0f / static_cast<float>(count));
    float radius = 0.0f;
    for (const app::Vec2& p : head.points)
        radius = std::max(radius, std::abs(p.y - centre.y));
    CHECK(middle.y > centre.y + 0.25f * radius);
    CHECK(std::abs(middle.x - centre.x) < 20.0f);

    // Dark again once it has died away.
    double t = 1.0 + 2.0 / 60.0;
    for (int i = 0; i < 4 * 60; ++i, t += 1.0 / 60.0)
        frame(t);
    const RecordingCanvas late = frame(t);
    float left = 0.0f;
    for (const auto& c : late.largest().colours)
        left = std::max(left, light(c));
    CHECK(left < 0.05f);
}

TEST_CASE("Hi-hat: the view tells how far apart the cymbals are, and the screen shows it") {
    auto program = compiled(makeHiHat());
    program->watch(true);
    SynthProgram::RenderParams params;
    std::vector<float> l(800), r(800);
    auto stopView = [&](float lift) {
        params.controls.pedalLift = lift;
        program->wake();
        for (int i = 0; i < 10; ++i)
            program->render(params, l.data(), r.data(), 800);
        InstrumentView view;
        program->fillView(view);
        for (int i = 0; i < view.nodeCount; ++i)
            if (view.nodes[static_cast<std::size_t>(i)].type == NodeType::Stop)
                return std::pair{view, view.nodes[static_cast<std::size_t>(i)]};
        FAIL("no Stop in the view");
        return std::pair{view, NodeView{}};
    };
    const auto [openView, open] = stopView(1.0f);
    CHECK(open.control[0] == doctest::Approx(12.0f)); // mm: wide open
    CHECK(open.control[1] == 0.0f);
    CHECK(openView.bodyCount == 1);
    CHECK(openView.bodies[0].type == NodeType::Cymbal);
    CHECK(open.touches == openView.bodies[0].id);
    const auto [halfView, half] = stopView(0.7f);
    CHECK(half.control[0] > 0.0f);
    CHECK(half.control[0] < 0.25f);
    const auto [closedView, closed] = stopView(0.0f); // the foot let go: it drops back
    CHECK(closed.control[0] < 0.0f); // pressed together
    CHECK(closed.control[1] > 0.5f);

    // The side view draws the top cymbal higher the further apart they are.
    auto topCymbal = [](const InstrumentView& v) {
        InstrumentView view = v;
        view.pad = 6;
        view.synth = true;
        app::InstrumentVisual visual;
        RecordingCanvas canvas;
        visual.draw(canvas, view, nullptr, 1.0);
        return canvas.highestLineOnTheRight;
    };
    CHECK(topCymbal(openView) < topCymbal(halfView) - 5.0f);
    CHECK(topCymbal(halfView) <= topCymbal(closedView));
}

TEST_CASE("Main screen draws every instrument, a sample pad and no pad at all") {
    for (const SynthPatch& patch : {makeHandDrum(), makeTablaDayan(), makeTablaBayan(), makeSnare(), makeMarimba(), makeRockKick(), makeJazzKick(), makeHiHat(),
                                    makeTambourine(), makeTambourineDouble(), makeTambourineHeadless(), makeTambourineHeadlessDouble(), makeThinCrash(), makeMediumCrash()}) {
        INFO(patch.name);
        auto program = compiled(patch);
        program->watch(true);
        SynthProgram::RenderParams params;
        params.controls.handAmount = 0.5f;
        params.controls.pressure = 0.5f;
        params.controls.pedalLift = 0.7f; // a hi-hat half open
        params.controls.side = 0.6f;  // a tambourine moved
        std::vector<float> l(800), r(800);
        app::InstrumentVisual visual;
        InstrumentView view;
        view.pad = 3;
        view.synth = true;
        for (int i = 0; i < 30; ++i) {
            if (i == 2) {
                program->strike(0.9f);
                view.hits = 1;
            }
            program->render(params, l.data(), r.data(), 800);
            program->fillView(view);
            RecordingCanvas canvas;
            visual.draw(canvas, view, nullptr, i / 60.0);
            CHECK(canvas.shapes > 5);
        }
    }
    app::InstrumentVisual visual;
    InstrumentView view;
    RecordingCanvas empty;
    visual.draw(empty, view, nullptr, 0.0); // nothing struck yet
    CHECK(empty.shapes > 0);
    view.pad = 1;
    view.hits = 1;
    app::TouchPadState touch;
    touch.held = true;
    touch.pressure = 0.5f;
    touch.side = -0.4f;
    touch.touches[0].down = true;
    touch.touches[0].position = 0.6f;
    RecordingCanvas sample;
    visual.draw(sample, view, &touch, 0.1);
    CHECK(sample.shapes > 4);
}

TEST_CASE("Main screen: a kick shows the drum from the side as well, a one-headed drum does not") {
    auto highestOnTheRight = [](const SynthPatch& patch) {
        auto program = compiled(patch);
        program->watch(true);
        SynthProgram::RenderParams params;
        std::vector<float> l(800), r(800);
        app::InstrumentVisual visual;
        InstrumentView view;
        view.pad = 0;
        view.synth = true;
        float highest = 1e9f;
        for (int i = 0; i < 10; ++i) {
            if (i == 1) {
                program->strike(0.9f);
                view.hits = 1;
            }
            program->render(params, l.data(), r.data(), 800);
            program->fillView(view);
            RecordingCanvas canvas;
            visual.draw(canvas, view, nullptr, i / 60.0);
            highest = canvas.highestLineOnTheRight;
        }
        return highest;
    };
    for (const SynthPatch& kick : {makeRockKick(), makeJazzKick()}) {
        INFO(kick.name);
        CHECK(highestOnTheRight(kick) < 160.0f); // the shell, down from the top of the column
    }
    CHECK(highestOnTheRight(makeHandDrum()) > 300.0f); // only the cards
}

TEST_CASE("Main screen: a tambourine shows its jingles, and from the side the frame moving with the hand") {
    for (const SynthPatch& patch : {makeTambourine(), makeTambourineHeadlessDouble()}) {
        INFO(patch.name);
        auto program = compiled(patch);
        program->watch(true);
        SynthProgram::RenderParams params;
        std::vector<float> l(800), r(800);
        app::InstrumentVisual visual;
        InstrumentView view;
        view.pad = 4;
        view.synth = true;
        float leftmost = 1e9f, rightmost = -1e9f;
        float hardest = 0.0f;
        for (int i = 0; i < 40; ++i) { // shaken to the right, then to the left
            params.controls.side = i < 20 ? 1.0f : -1.0f;
            program->wake();
            program->render(params, l.data(), r.data(), 800);
            program->fillView(view);
            REQUIRE(view.jingles.id != 0);
            for (float hit : view.jingles.hit)
                hardest = std::max(hardest, hit);
            RecordingCanvas canvas;
            visual.draw(canvas, view, nullptr, i / 60.0);
            CHECK(canvas.shapes > 40);
            leftmost = std::min(leftmost, view.jingles.frame);
            rightmost = std::max(rightmost, view.jingles.frame);
        }
        MESSAGE(patch.name, ": the frame went from ", leftmost, " to ", rightmost, " mm; hardest clash ", hardest, " m/s");
        CHECK(rightmost > 30.0f);
        CHECK(leftmost < -30.0f);
        CHECK(hardest > 0.1f);
    }
}

TEST_CASE("Main screen: a crash shows from the side on its stand, rocking after a hit; its bell glows when struck") {
    for (const SynthPatch& patch : {makeThinCrash(), makeMediumCrash()}) {
        INFO(patch.name);
        // Struck at `position`; then 0.5 s of frames. The furthest it leaned, the highest line in the
        // column on the right, and the discs in the last frame.
        struct Seen {
            float lean = 0.0f, highest = 1e9f;
            int discs = 0;
        };
        auto play = [&](float position) {
            auto program = compiled(patch);
            program->watch(true);
            SynthProgram::RenderParams params;
            params.controls.position = position;
            std::vector<float> l(800), r(800);
            app::InstrumentVisual visual;
            InstrumentView view;
            view.pad = 2;
            view.synth = true;
            Seen seen;
            for (int i = 0; i < 30; ++i) {
                if (i == 1) {
                    program->strike(0.9f);
                    view.hits = 1;
                }
                program->render(params, l.data(), r.data(), 800);
                program->fillView(view);
                RecordingCanvas canvas;
                visual.draw(canvas, view, nullptr, i / 60.0);
                for (int n = 0; n < view.nodeCount; ++n)
                    if (view.nodes[static_cast<std::size_t>(n)].type == NodeType::Swing)
                        seen.lean = std::max(seen.lean, std::abs(view.nodes[static_cast<std::size_t>(n)].control[0]));
                seen.highest = std::min(seen.highest, canvas.highestLineOnTheRight);
                seen.discs = canvas.discs; // in the last frame: the strike gone, the bell still ringing
            }
            return seen;
        };
        const Seen edge = play(1.0f), bell = play(0.0f);
        MESSAGE(patch.name, ": leans ", edge.lean * 30.0f, " degrees; discs drawn, edge ", edge.discs, ", bell ", bell.discs);
        CHECK(edge.highest < 200.0f); // the column on the right: the crash from the side
        CHECK(edge.lean * 30.0f > 3.0f);
        CHECK(bell.discs > edge.discs); // the bell glowing, from above and from the side
    }
}

TEST_CASE("Main screen: a finger scraping the head leaves a streak behind it, which fades") {
    auto program = compiled(makeSnare());
    program->watch(true);
    SynthProgram::RenderParams params;
    std::vector<float> l(800), r(800);
    app::InstrumentVisual visual;
    InstrumentView view;
    view.pad = 0;
    view.synth = true;
    double t = 1.0;
    auto frame = [&] {
        program->wake();
        program->render(params, l.data(), r.data(), 800); // 1/60 s
        program->fillView(view);
        RecordingCanvas canvas;
        visual.draw(canvas, view, nullptr, t);
        t += 1.0 / 60.0;
        return canvas.shapes;
    };
    const int still = frame();
    params.controls.scrape = 0.8f;
    int scraping = 0;
    for (int i = 0; i < 12; ++i) { // dragged up the strip
        params.controls.scrapePosition = 0.3f + 0.04f * static_cast<float>(i);
        scraping = frame();
    }
    CHECK(scraping >= still + 10); // a line from each mark to the next, and the tip
    params.controls.scrape = 0.0f;
    for (int i = 0; i < 40; ++i)
        frame();
    CHECK(frame() <= still);
}
