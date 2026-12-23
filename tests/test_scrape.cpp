// Scraping: a pressed finger dragged along a touch strip. How fast it moves is measured on the
// control thread (ScrapeTracker, DrumMachine); the instrument hears it through the Scrape node,
// and a Scraper drags over the body.

#include "totem/app/DrumMachine.h"
#include "totem/app/PadParameters.h"
#include "totem/app/ScrapeTracker.h"
#include "totem/engine/Engine.h"
#include "totem/engine/synth/SynthPatch.h"
#include "totem/engine/synth/SynthProgram.h"
#include "totem/hal/SimControlSurface.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace totem;
using app::ScrapeTracker;
using namespace std::chrono_literals;

namespace {

constexpr double kRate = 48000.0;
using Signal = std::vector<float>;

std::unique_ptr<SynthProgram> compiled(const SynthPatch& patch) {
    std::string error;
    auto program = compilePatch(patch, error);
    INFO(error);
    REQUIRE(program != nullptr);
    program->prepare(kRate);
    return program;
}

struct Player {
    std::unique_ptr<SynthProgram> program;
    SynthProgram::RenderParams params;

    explicit Player(const SynthPatch& patch) : program(compiled(patch)) {}
    Signal render(double seconds) {
        const auto frames = static_cast<std::size_t>(seconds * kRate);
        std::vector<float> l(frames), r(frames);
        program->wake();
        program->render(params, l.data(), r.data(), static_cast<int>(frames));
        Signal out(frames);
        for (std::size_t i = 0; i < frames; ++i)
            out[i] = (l[i] + r[i]) * 0.70710678f;
        return out;
    }
    // Dragged steadily at `scrape`, at `position`: the sound once it has settled.
    Signal scrape(float scrape, float position, double seconds = 0.5) {
        params.controls.fingerDown = 1.0f; // the finger is on the strip: a stick lies on the head
        params.controls.scrape = scrape;
        params.controls.scrapePosition = position;
        render(0.05);
        return render(seconds);
    }
};

double rms(const Signal& s) {
    double sum = 0.0;
    for (float x : s)
        sum += static_cast<double>(x) * x;
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(1, s.size())));
}

double brightness(const Signal& s) { // average frequency of the energy, roughly
    double slope = 0.0, energy = 0.0;
    for (std::size_t i = 1; i < s.size(); ++i) {
        slope += std::pow(static_cast<double>(s[i]) - s[i - 1], 2);
        energy += static_cast<double>(s[i]) * s[i];
    }
    return std::sqrt(slope / energy) * kRate / 6.2832;
}

// Level of the band around one frequency (a Hann window), averaged over a few neighbours.
double levelAt(const Signal& s, double hz) {
    double re = 0.0, im = 0.0;
    const auto n = static_cast<double>(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        const double window = 0.5 - 0.5 * std::cos(6.283185307 * static_cast<double>(i) / n);
        const double t = 6.283185307 * hz * static_cast<double>(i) / kRate;
        re += window * s[i] * std::cos(t);
        im += window * s[i] * std::sin(t);
    }
    return 4.0 * std::hypot(re, im) / n;
}

std::uint16_t scraperOf(const SynthPatch& patch) {
    const PatchNode* n = patch.findType(NodeType::Scraper);
    REQUIRE(n != nullptr);
    return n->id;
}

// Without stick-slip: the grit alone.
SynthPatch gritOnly(SynthPatch patch) {
    patch.set(scraperOf(patch), param::scraper::Stickiness, 0.0f);
    return patch;
}

// Without grit: the stick-slip alone.
SynthPatch slipOnly(SynthPatch patch, float grip = 1.0f) {
    patch.set(scraperOf(patch), param::scraper::Level, 0.0f);
    patch.set(scraperOf(patch), param::scraper::Stickiness, grip);
    return patch;
}

double mean(const Signal& s) {
    double sum = 0.0;
    for (float x : s)
        sum += x;
    return sum / static_cast<double>(std::max<std::size_t>(1, s.size()));
}

// The strongest frequency between lo and hi Hz.
double strongest(const Signal& s, double lo, double hi) {
    double best = 0.0, at = lo;
    for (double hz = lo; hz < hi; hz *= 1.005)
        if (const double a = levelAt(s, hz); a > best) {
            best = a;
            at = hz;
        }
    return at;
}

SynthPatch allPresets(int i) {
    switch (i) {
    case 0: return makeHandDrum();
    case 1: return makeTablaDayan();
    case 2: return makeTablaBayan();
    case 3: return makeSnare();
    case 4: return makeMarimba();
    case 5: return makeRockKick();
    case 6: return makeJazzKick();
    case 7: return makeHiHat();
    case 8: return makeTambourine();
    case 9: return makeTambourineDouble();
    case 10: return makeTambourineHeadless();
    case 11: return makeTambourineHeadlessDouble();
    case 12: return makeThinCrash();
    default: return makeMediumCrash();
    }
}
constexpr int kPresets = 14;

hal::StripFrame finger(float position) {
    hal::StripFrame f;
    f.touches[f.count++] = {position, 0.3f};
    return f;
}

} // namespace

TEST_CASE("Scrape tracker: a finger lying still doesn't scrape, one dragged does") {
    const auto start = ScrapeTracker::Clock::time_point{} + 1h;
    ScrapeTracker still;
    still.land(0.5f, start);
    for (int i = 1; i <= 20; ++i) // jitter
        still.move(0.5f + (i % 2 == 0 ? 0.002f : -0.002f), start + i * 10ms);
    CHECK(still.speed(start + 200ms) == 0.0f);

    ScrapeTracker dragged;
    dragged.land(0.2f, start);
    auto now = start;
    for (int i = 1; i <= 20; ++i) { // 2 strip lengths a second
        now = start + i * 10ms;
        dragged.move(0.2f + 0.02f * static_cast<float>(i), now);
    }
    CHECK(dragged.speed(now) == doctest::Approx(2.0).epsilon(0.05));
    CHECK(dragged.speed(now + ScrapeTracker::kHold) == dragged.speed(now)); // between two readings
    CHECK(dragged.speed(now + ScrapeTracker::kHold + ScrapeTracker::kFade / 2) < dragged.speed(now));
    CHECK(dragged.speed(now + ScrapeTracker::kHold + ScrapeTracker::kFade) == 0.0f); // it has stopped

    // Moving again after lying still: no slow first reading over the long wait.
    now += 1s;
    dragged.move(0.7f, now);
    CHECK(dragged.speed(now) == 0.0f);
    dragged.move(0.72f, now + 10ms);
    CHECK(dragged.speed(now + 10ms) > 1.0f);
}

TEST_CASE("Scrape tracker: faster and firmer scrapes more") {
    CHECK(ScrapeTracker::amount(ScrapeTracker::kSlowest, 1.0f) == 0.0f);
    CHECK(ScrapeTracker::amount(0.1f, 1.0f) == 0.0f);
    CHECK(ScrapeTracker::amount(ScrapeTracker::kFastest * 2.0f, 1.0f) == 1.0f);
    CHECK(ScrapeTracker::amount(ScrapeTracker::kFastest, 0.0f) == doctest::Approx(ScrapeTracker::kLightest)); // touching, unpressed
    CHECK(ScrapeTracker::amount(1.0f, 0.0f) < ScrapeTracker::amount(2.0f, 0.0f));
    CHECK(ScrapeTracker::amount(1.0f, 0.2f) < ScrapeTracker::amount(1.0f, 0.8f));
}

TEST_CASE("Scraping: every instrument has a Scrape input and a Scraper on its body, and all its settings can be edited") {
    for (int i = 0; i < kPresets; ++i) {
        const SynthPatch patch = allPresets(i);
        INFO(patch.name);
        const PatchNode* input = patch.findType(NodeType::Scrape);
        REQUIRE(input != nullptr);
        const auto scraper = scraperOf(patch);
        auto linked = [&](std::uint16_t from, int output, std::uint16_t to, int param) {
            return std::any_of(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
                return l.from == from && l.fromOutput == output && l.to == to && l.toParam == param;
            });
        };
        CHECK(linked(input->id, 0, scraper, param::scraper::Drag));
        CHECK(linked(input->id, 1, scraper, param::scraper::Position));
        CHECK(std::any_of(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
            const PatchNode* to = patch.findNode(l.to);
            return l.from == scraper && to != nullptr &&
                   (to->type == NodeType::Head || to->type == NodeType::Bar || to->type == NodeType::Cymbal);
        }));
        // The edit pages have room for every setting.
        std::size_t settings = 3; // the pad's own pitch, level and pan
        for (const PatchNode& n : patch.nodes)
            settings += nodeInfo(n.type).params.size();
        settings += 4; // where it stands in the room
        CHECK(app::allParameters(&patch).size() == settings);
    }
}

TEST_CASE("Scraping: a finger dragged over a hand drum makes a sound, without a strike") {
    Player player(gritOnly(makeHandDrum()));
    const Signal still = player.scrape(0.0f, 0.3f);
    const Signal gentle = player.scrape(0.2f, 0.3f);
    const Signal fast = player.scrape(1.0f, 0.3f);
    MESSAGE("hand drum scraped: still ", rms(still), ", gentle ", rms(gentle), ", fast ", rms(fast));
    CHECK(rms(still) == 0.0);
    CHECK(rms(gentle) > 1e-4);
    CHECK(rms(fast) > 2.0 * rms(gentle));

    // A quick hit, for scale: a fast scrape is clearly quieter than a firm slap.
    Player hit(makeHandDrum());
    hit.program->strike(0.8f);
    const Signal slap = hit.render(0.5);
    MESSAGE("hand drum hit 0.8: ", rms(slap));
    CHECK(rms(fast) < rms(slap));

    // Let go: it falls silent, and the instrument goes to sleep.
    player.scrape(0.0f, 0.3f, 1.0);
    CHECK_FALSE(player.program->active());
}

TEST_CASE("Scraping: Level 0 is silent, and other instruments can be set not to scrape at all") {
    // Without its grit and without the stick hopping when dragged (its Drag link), a drag sounds
    // just as a finger lying still does.
    SynthPatch patch = makeSnare();
    patch.set(scraperOf(patch), param::scraper::Level, 0.0f);
    const PatchNode* stick = patch.findType(NodeType::Striker);
    REQUIRE(stick != nullptr);
    std::erase_if(patch.links, [&](const PatchLink& l) { return l.to == stick->id && l.toParam == param::striker::Drag; });
    Player dragged(patch), still(patch);
    const Signal a = dragged.scrape(1.0f, 0.5f), b = still.scrape(0.0f, 0.5f);
    double difference = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i)
        difference = std::max(difference, std::abs(static_cast<double>(a[i]) - b[i]));
    CHECK(difference == 0.0);
}

TEST_CASE("Scraping: where it scrapes decides which modes ring") {
    // At the centre of a skin only its round modes move, so the first one with a nodal line across
    // it (1.59 times the pitch) can't be pushed there; off-centre it rings.
    SynthPatch patch = gritOnly(makeHandDrum());
    patch.set(patch.findType(NodeType::Head)->id, param::body::Tension, 0.0f); // its pitch stays put
    Player centre(patch), aside(patch);
    const double hz = 160.0 * 3.8317 / 2.4048;
    const double atCentre = levelAt(centre.scrape(1.0f, 0.5f), hz); // the hand drum's Centre is 0.5
    const double offCentre = levelAt(aside.scrape(1.0f, 0.75f), hz);
    MESSAGE("hand drum (1,1) mode scraped: centre ", atCentre, ", halfway out ", offCentre);
    CHECK(offCentre > 5.0 * atCentre);
}

TEST_CASE("Scraping: harder is brighter, coarser grit is fewer, louder ticks") {
    SynthPatch soft = gritOnly(makeHandDrum()), hard = gritOnly(makeHandDrum()); // (a snare's wires would add their own buzz)
    soft.set(scraperOf(soft), param::scraper::Hardness, 0.0f);
    hard.set(scraperOf(hard), param::scraper::Hardness, 1.0f);
    Player a(soft), b(hard);
    const double dull = brightness(a.scrape(1.0f, 0.5f));
    const double bright = brightness(b.scrape(1.0f, 0.5f));
    MESSAGE("hand drum scraped: soft ", dull, " Hz, hard ", bright, " Hz");
    CHECK(bright > 1.5 * dull);

    // Peak against rms: a coarse surface is a few big knocks, a fine one a smooth hiss.
    auto crest = [](const Signal& s) {
        float most = 0.0f;
        for (float x : s)
            most = std::max(most, std::abs(x));
        return most / rms(s);
    };
    SynthPatch coarse = gritOnly(makeHandDrum()), fine = gritOnly(makeHandDrum());
    coarse.set(scraperOf(coarse), param::scraper::Grain, 30.0f);
    fine.set(scraperOf(fine), param::scraper::Grain, 6000.0f);
    Player c(coarse), f(fine);
    const double ticks = crest(c.scrape(0.5f, 0.3f));
    const double hiss = crest(f.scrape(0.5f, 0.3f));
    MESSAGE("hand drum peak/rms: coarse ", ticks, ", fine ", hiss);
    CHECK(ticks > 1.5 * hiss);
}

TEST_CASE("Scraping: ridges make a pitch, as fast as the ridges go by") {
    auto zip = [](float ridges, float drag) {
        SynthPatch patch = gritOnly(makeHiHat());
        const auto scraper = scraperOf(patch);
        patch.set(scraper, param::scraper::Ridges, ridges);
        patch.set(scraper, param::scraper::Grain, 1000.0f);
        Player player(patch);
        const Signal s = player.scrape(drag, 0.6f, 1.0);
        // The knock rate against the band between it and its second harmonic.
        const double hz = 1000.0 * drag;
        return levelAt(s, hz) / (0.5 * (levelAt(s, 1.37 * hz) + levelAt(s, 1.61 * hz)));
    };
    const double ridged = zip(1.0f, 0.6f);
    const double gritty = zip(0.0f, 0.6f);
    MESSAGE("hi-hat at the ridge rate / between: ridged ", ridged, ", grit ", gritty);
    CHECK(ridged > 4.0);
    CHECK(ridged > 3.0 * gritty);
}

TEST_CASE("Scraping: the bayan's pitch bends up with the drag, unless its link is taken out") {
    auto pitchWhileScraped = [](const SynthPatch& patch) {
        Player player(patch);
        player.program->watch(true);
        player.scrape(1.0f, 0.4f, 0.3);
        InstrumentView view;
        player.program->fillView(view);
        REQUIRE(view.bodyCount > 0);
        return view.bodies[0].pitch;
    };
    SynthPatch bending = gritOnly(makeTablaBayan());
    const float bent = pitchWhileScraped(bending);
    MESSAGE("bayan scraped: ", bent, " Hz (98 Hz unscraped)");
    CHECK(12.0f * std::log2(bent / 98.0f) == doctest::Approx(3.0).epsilon(0.15));

    SynthPatch straight = gritOnly(makeTablaBayan());
    const auto input = straight.findType(NodeType::Scrape)->id;
    const auto head = straight.findType(NodeType::Head)->id;
    for (PatchLink& l : straight.links)
        if (l.from == input && l.to == head)
            l.amount = 0.0f;
    CHECK(pitchWhileScraped(straight) == doctest::Approx(98.0f).epsilon(0.001));
}

TEST_CASE("Stick-slip: Stickiness 0 slides smoothly, Stickiness makes a finger catch and slip") {
    const Signal smooth = Player(slipOnly(makeHandDrum(), 0.0f)).scrape(0.6f, 0.7f);
    const Signal catching = Player(slipOnly(makeHandDrum(), 1.0f)).scrape(0.6f, 0.7f);
    MESSAGE("hand drum dragged, no grit: Stickiness 0 ", rms(smooth), ", Stickiness 1 ", rms(catching), ", mean ", mean(catching));
    CHECK(rms(smooth) == 0.0);
    CHECK(rms(catching) > 1e-3);
    CHECK(std::abs(mean(catching)) < 0.02 * rms(catching)); // dragging the skin aside is no sound
}

TEST_CASE("Stick-slip: the slips come quicker the faster the drag, and the harder the tip") {
    // The friction itself, heard straight from the Scraper's Slip output (and not the skin): a
    // sawtooth, one tooth a slip.
    auto rate = [](float drag, float hardness) {
        SynthPatch patch = slipOnly(makeHandDrum());
        const auto scraper = scraperOf(patch);
        const auto output = patch.findType(NodeType::Output)->id;
        patch.set(scraper, param::scraper::Hardness, hardness);
        std::erase_if(patch.links, [&](const PatchLink& l) { return l.to == output; });
        std::string error;
        REQUIRE(patch.connect({scraper, 1, output, 0, 0.01f}, error));
        const Signal s = Player(patch).scrape(drag, 0.7f, 1.0);
        return strongest(s, 5.0, 2000.0);
    };
    const double slow = rate(0.15f, 0.3f), fast = rate(0.8f, 0.3f), hard = rate(0.15f, 0.8f);
    MESSAGE("slips a second: slow drag ", slow, ", fast drag ", fast, ", slow with a harder tip ", hard);
    CHECK(fast > 1.3 * slow);
    CHECK(hard > 1.3 * slow);
}

TEST_CASE("Stick-slip: a gripping finger sets a marimba bar singing at its own pitch, as a bow does") {
    // (Dragged fast right at the end, it can slip out of step, as a bow pressed too lightly does.)
    for (const float drag : {0.2f, 0.4f}) {
        const Signal s = Player(slipOnly(makeMarimba())).scrape(drag, 0.7f, 1.0);
        const double hz = strongest(s, 100.0, 2000.0);
        MESSAGE("marimba bowed at ", drag, ": strongest ", hz, " Hz (pitch 261.6), rms ", rms(s));
        CHECK(hz == doctest::Approx(261.63).epsilon(0.03));
    }
}

TEST_CASE("Stick-slip: a thumb pushed over the tambourine's skin keeps its jingles rattling") {
    auto jingling = [](bool linked) {
        SynthPatch patch = makeTambourine();
        if (!linked)
            std::erase_if(patch.links, [&](const PatchLink& l) { return l.from == scraperOf(patch) && l.fromOutput == 1; });
        Player player(patch);
        player.program->watch(true);
        player.scrape(0.3f, 0.8f, 1.0);
        InstrumentView view;
        player.program->fillView(view);
        float clashes = 0.0f;
        for (int i = 0; i < view.nodeCount; ++i)
            if (view.nodes[static_cast<std::size_t>(i)].type == NodeType::Jingles)
                clashes = view.nodes[static_cast<std::size_t>(i)].level;
        return clashes;
    };
    const float roll = jingling(true), still = jingling(false);
    MESSAGE("tambourine thumb roll, jingles: ", roll, "; without the Slip link: ", still);
    CHECK(roll > 1e-3f);
    CHECK(roll > 10.0f * still);
}

TEST_CASE("Scraping: the engine wakes a pad that is scraped, and lets it sleep when it stops") {
    Engine engine;
    engine.prepare(kRate);
    auto program = compiled(makeSnare());
    std::vector<float> l(64), r(64);
    auto send = [&](const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); };
    auto loudest = [&](int blocks) {
        float most = 0.0f;
        for (int b = 0; b < blocks; ++b) {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            engine.process(l.data(), r.data(), 64);
            for (float x : l)
                most = std::max(most, std::abs(x));
        }
        return most;
    };
    send(cmd::setPadProgram(0, program.get()));
    CHECK(loudest(100) == 0.0f);
    send(cmd::padControl(0, kFingerDownControl, 1.0f)); // the finger on the strip lays the stick on the head
    send(cmd::padControl(0, kScrapePositionControl, 0.6f));
    send(cmd::padControl(0, kScrapeControl, 0.8f));
    CHECK(loudest(200) > 1e-4f);
    send(cmd::padControl(0, kScrapeControl, 0.0f));
    send(cmd::padControl(0, kFingerDownControl, 0.0f));
    loudest(2000);
    CHECK(loudest(10) == 0.0f);
}

TEST_CASE("Drum machine: a finger dragged along a strip scrapes, one lying still doesn't") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    const auto& pad = machine.touchPad(1);

    // A finger lands and lies still: resting, not scraping.
    surface.setStrip(1, finger(0.3f));
    machine.update();
    std::this_thread::sleep_for(50ms);
    machine.update();
    CHECK(pad.touches[0].down);
    CHECK(pad.scrape == 0.0f);
    CHECK(pad.fingerDown); // the hand is down near the head: a stick lies there

    // Dragged up the strip, about 0.03 every 10 ms (the sleeps may be longer): it scrapes.
    float position = 0.3f;
    for (int i = 0; i < 8; ++i) {
        position += 0.03f;
        surface.setStrip(1, finger(position));
        machine.update();
        std::this_thread::sleep_for(10ms);
    }
    machine.update();
    MESSAGE("scrape sent: ", pad.scrape, " at ", pad.scrapePosition);
    CHECK(pad.scrape > 0.0f);
    CHECK(pad.scrapePosition == doctest::Approx(position).epsilon(0.05));

    // It stops, still on the strip: the scrape dies away.
    std::this_thread::sleep_for(ScrapeTracker::kHold + ScrapeTracker::kFade + 20ms);
    machine.update();
    CHECK(pad.scrape == 0.0f);
    CHECK(pad.fingerDown);

    // Lifted off the strip: the hand lifts.
    surface.setStrip(1, {});
    machine.update();
    CHECK_FALSE(pad.fingerDown);
}
