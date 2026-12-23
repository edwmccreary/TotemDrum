// A stick in a hand: with the hand down near the head (a finger left on the strip) it bounces, as
// freely as the grip lets it; lifted, it leaves the head and stops. Dragged, a loose stick hops
// along and a firm one scrapes.

#include "totem/app/Presets.h"
#include "totem/engine/synth/SynthPatch.h"
#include "totem/engine/synth/SynthProgram.h"

#include <doctest/doctest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace totem;

namespace {

constexpr double kRate = 48000.0;
constexpr int kBlock = 16;

std::uint16_t firstOf(const SynthPatch& patch, NodeType type) {
    const PatchNode* n = patch.findType(type);
    REQUIRE(n != nullptr);
    return n->id;
}

SynthPatch withGrip(SynthPatch patch, float grip) {
    patch.set(firstOf(patch, NodeType::Striker), param::striker::Grip, grip);
    return patch;
}

// Plays an instrument block by block, watching when its stick lands on the head.
struct Rig {
    std::unique_ptr<SynthProgram> program;
    SynthProgram::RenderParams params;
    std::unique_ptr<InstrumentView> view = std::make_unique<InstrumentView>();
    std::uint16_t stick = 0;
    // A bounce: the stick rose at least kBounce off the head and came down again. Smaller ones are
    // a stick lying on a ringing head and knocked by it.
    static constexpr float kBounce = 0.002f;
    std::vector<double> landings; // seconds
    float risen = 1.0f;           // m, the highest since it last touched (the first landing counts)
    std::vector<float> sound;
    double time = 0.0;
    bool off = true;
    double offTime = 0.0; // seconds of blocks spent off the head

    explicit Rig(const SynthPatch& patch) : stick(firstOf(patch, NodeType::Striker)) {
        std::string error;
        program = compilePatch(patch, error);
        INFO(error);
        REQUIRE(program != nullptr);
        program->prepare(kRate);
    }
    void strike(float velocity) { program->strike(velocity); }
    void run(double seconds) {
        float l[kBlock], r[kBlock];
        for (int n = static_cast<int>(seconds * kRate / kBlock); n > 0; --n) {
            std::fill(l, l + kBlock, 0.0f);
            std::fill(r, r + kBlock, 0.0f);
            program->wake();
            program->render(params, l, r, kBlock);
            for (int i = 0; i < kBlock; ++i)
                sound.push_back(l[i] + r[i]);
            program->fillView(*view);
            const float lift = view->node(stick)->control[1];
            risen = std::max(risen, view->node(stick)->control[2]);
            if (off && lift < 0.5f) {
                if (risen >= kBounce)
                    landings.push_back(time);
                risen = 0.0f;
            }
            off = lift >= 0.5f;
            offTime += lift * kBlock / kRate;
            time += kBlock / kRate;
        }
    }
    bool touching() const { return view->node(stick)->touching; }
    double rms(double from, double to) const {
        double sum = 0.0;
        const auto a = static_cast<std::size_t>(from * kRate), b = std::min(sound.size(), static_cast<std::size_t>(to * kRate));
        for (std::size_t i = a; i < b; ++i)
            sum += static_cast<double>(sound[i]) * sound[i];
        return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(1, b - a)));
    }
};

// Strikes with the finger left on the strip (or not) and counts the landings.
Rig hit(const SynthPatch& patch, bool down, float velocity = 0.8f, float pressure = 0.0f, double seconds = 1.5) {
    Rig rig(patch);
    rig.params.controls.fingerDown = down ? 1.0f : 0.0f;
    rig.params.controls.pressure = pressure;
    rig.strike(velocity);
    rig.run(seconds);
    return rig;
}

} // namespace

TEST_CASE("Stick bounce: lifted, the stick touches once; down, a loose stick bounces on, quicker each time") {
    const Rig lifted = hit(withGrip(makeSnare(), 0.0f), false);
    CHECK(lifted.landings.size() == 1);
    CHECK_FALSE(lifted.touching());

    const Rig loose = hit(withGrip(makeSnare(), 0.0f), true);
    MESSAGE("loose: ", loose.landings.size(), " landings, the last at ", loose.landings.back(), " s");
    REQUIRE(loose.landings.size() >= 5);
    // The flights get shorter: on the whole (the ringing head throws each bounce a little), and
    // the last ones much shorter than the first.
    int shorter = 0;
    for (std::size_t i = 2; i < loose.landings.size(); ++i)
        shorter += loose.landings[i] - loose.landings[i - 1] < loose.landings[i - 1] - loose.landings[i - 2] ? 1 : 0;
    CHECK(shorter >= static_cast<int>(loose.landings.size() - 2) / 2);
    const std::size_t n = loose.landings.size();
    CHECK(loose.landings[n - 1] - loose.landings[n - 2] < 0.5 * (loose.landings[1] - loose.landings[0]));
    // It settles, lying on the head.
    CHECK(loose.touching());
    CHECK(loose.landings.back() < 1.2);
}

TEST_CASE("Stick bounce: the firmer the grip, the fewer the bounces; held tight it doesn't bounce") {
    std::size_t before = 1000;
    for (const float grip : {0.0f, 0.3f, 0.5f, 0.7f, 1.0f}) {
        const Rig rig = hit(withGrip(makeSnare(), grip), true);
        MESSAGE("grip ", grip, ": ", rig.landings.size(), " landings");
        CHECK(rig.landings.size() <= before);
        before = rig.landings.size();
    }
    const Rig tight = hit(withGrip(makeSnare(), 1.0f), true);
    CHECK(tight.landings.size() <= 2); // it may be lowered back onto the head, softly
    if (tight.landings.size() == 2)
        CHECK(tight.rms(tight.landings[1], tight.landings[1] + 0.02) < 0.05 * tight.rms(0.0, 0.02));
}

TEST_CASE("Stick bounce: a harder hit bounces longer; pressing gives shorter, faster bounces") {
    const SynthPatch loose = withGrip(makeSnare(), 0.2f);
    const Rig soft = hit(loose, true, 0.3f);
    const Rig hard = hit(loose, true, 1.0f);
    MESSAGE("soft: ", soft.landings.size(), " landings until ", soft.landings.back(), " s; hard: ", hard.landings.size(),
            " until ", hard.landings.back(), " s");
    CHECK(hard.landings.back() > soft.landings.back());
    REQUIRE(soft.landings.size() >= 2);
    CHECK(hard.landings[1] - hard.landings[0] > soft.landings[1] - soft.landings[0]); // higher, so longer in the air

    const Rig pressed = hit(loose, true, 1.0f, 1.0f);
    REQUIRE(pressed.landings.size() >= 2);
    MESSAGE("pressed: ", pressed.landings.size(), " landings until ", pressed.landings.back(), " s");
    CHECK(pressed.landings[1] - pressed.landings[0] < 0.5 * (hard.landings[1] - hard.landings[0]));
    CHECK(pressed.landings.back() < hard.landings.back());
}

TEST_CASE("Stick bounce: lifting the finger carries the stick away, and the bouncing stops") {
    Rig rig(withGrip(makeSnare(), 0.0f));
    rig.params.controls.fingerDown = 1.0f;
    rig.strike(0.8f);
    rig.run(0.15);
    const std::size_t bounced = rig.landings.size();
    REQUIRE(bounced >= 1);
    rig.params.controls.fingerDown = 0.0f;
    rig.run(0.6);
    CHECK(rig.landings.size() <= bounced + 1); // at most the one already falling
    CHECK_FALSE(rig.touching());
}

TEST_CASE("Stick bounce: the finger down without a strike lays the stick on the head, quietly") {
    Rig rig(makeSnare());
    rig.params.controls.fingerDown = 1.0f;
    rig.run(0.3);
    CHECK(rig.touching());
    CHECK(rig.landings.size() == 1);
    CHECK(rig.rms(0.0, 0.3) < 1e-3);
}

TEST_CASE("Stick bounce: dragged, a loose stick hops along the head and a firm one scrapes") {
    auto drag = [](float grip) {
        Rig rig(withGrip(makeSnare(), grip));
        rig.params.controls.fingerDown = 1.0f;
        rig.run(0.2); // laid on the head
        rig.params.controls.scrape = 0.8f;
        rig.params.controls.scrapePosition = 0.5f;
        rig.landings.clear();
        rig.offTime = 0.0;
        rig.risen = 0.0f;
        rig.run(1.0);
        return rig;
    };
    const Rig loose = drag(0.0f);
    const Rig firm = drag(1.0f);
    MESSAGE("loose: ", loose.landings.size(), " landings, off the head ", loose.offTime, " s; firm: ",
            firm.landings.size(), ", ", firm.offTime, " s; scrape rms loose ", loose.rms(0.2, 1.2), " firm ",
            firm.rms(0.2, 1.2));
    CHECK(loose.landings.size() >= 5);
    CHECK(loose.offTime > 0.3);
    CHECK(firm.offTime < 0.1);
    CHECK(firm.landings.size() <= 1);
}

TEST_CASE("Stick bounce: a relaxed foot lets the kick's beater bounce; pressing buries it") {
    const Rig relaxed = hit(withGrip(makeRockKick(), 0.0f), true);
    MESSAGE("rock kick, loose: ", relaxed.landings.size(), " landings");
    CHECK(relaxed.landings.size() >= 3);
    const Rig buried = hit(withGrip(makeRockKick(), 0.0f), true, 0.8f, 1.0f);
    CHECK(buried.landings.back() < relaxed.landings.back());
}

TEST_CASE("Stick bounce: the stick instruments are wired for it, and an old Scraper Grip loads as Stickiness") {
    for (const SynthPatch& patch : {makeSnare(), makeHiHat(), makeThinCrash(), makeMediumCrash(), makeRockKick(), makeJazzKick()}) {
        INFO(patch.name);
        const std::uint16_t stick = firstOf(patch, NodeType::Striker);
        int hand = 0, press = 0, drag = 0, lift = 0;
        for (const PatchLink& l : patch.links) {
            if (l.to == stick && l.toParam == param::striker::Hand)
                ++hand;
            if (l.to == stick && l.toParam == param::striker::Press)
                ++press;
            if (l.to == stick && l.toParam == param::striker::Drag)
                ++drag;
            if (l.from == stick && l.fromOutput == 1)
                ++lift;
        }
        CHECK(hand == 1);
        CHECK(press == 1);
        CHECK(drag == 1);
        CHECK(lift == 1);
    }
    // A hand drum's striker is a hand: it doesn't stay on the head.
    const SynthPatch drum = makeHandDrum();
    for (const PatchLink& l : drum.links)
        CHECK_FALSE((l.to == firstOf(drum, NodeType::Striker) && l.toParam == param::striker::Hand));

    app::InstrumentPreset preset;
    std::string error;
    REQUIRE_MESSAGE(app::instrumentFromJson(
                        R"({"kind": "TotemDrum instrument", "version": 1, "name": "Old", "sound": "instrument",
                            "nodes": [{"id": 1, "type": "Scrape"}, {"id": 2, "type": "Scraper", "settings": {"Grip": 0.4}}],
                            "links": [{"from": 1, "output": "Amount", "to": 2, "setting": "Grip", "amount": 0.5}]})",
                        {}, preset, error),
                    error);
    REQUIRE(preset.patch);
    CHECK(preset.patch->get(2, param::scraper::Stickiness) == doctest::Approx(0.4f));
    REQUIRE(preset.patch->links.size() == 1);
    CHECK(preset.patch->links[0].toParam == param::scraper::Stickiness);
}
