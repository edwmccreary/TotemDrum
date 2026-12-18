// The percussion synthesizer: checks its physics, not just that it makes a sound.

#include "totem/engine/Engine.h"
#include "totem/engine/synth/SynthPatch.h"
#include "totem/engine/synth/SynthProgram.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace totem;

namespace {

constexpr double kRate = 48000.0;
using Signal = std::vector<float>;

std::unique_ptr<SynthProgram> compiled(const SynthPatch& patch, double rate = kRate) {
    std::string error;
    auto program = compilePatch(patch, error);
    INFO(error);
    REQUIRE(program != nullptr);
    program->prepare(rate);
    return program;
}

struct Player {
    std::unique_ptr<SynthProgram> program;
    SynthProgram::RenderParams params;

    explicit Player(const SynthPatch& patch, double rate = kRate) : program(compiled(patch, rate)) {}
    void render(Signal& out, int frames) {
        std::vector<float> l(static_cast<std::size_t>(frames)), r(l.size());
        program->render(params, l.data(), r.data(), frames);
        for (std::size_t i = 0; i < l.size(); ++i)
            out.push_back((l[i] + r[i]) * 0.70710678f);
    }
    Signal hit(float velocity, double seconds) {
        Signal out;
        program->strike(velocity);
        render(out, static_cast<int>(seconds * kRate));
        return out;
    }
};

double rms(const Signal& s, double from, double to, double rate = kRate) {
    double sum = 0.0;
    const auto a = static_cast<std::size_t>(from * rate), b = static_cast<std::size_t>(to * rate);
    for (std::size_t i = a; i < b; ++i)
        sum += static_cast<double>(s[i]) * s[i];
    return std::sqrt(sum / static_cast<double>(b - a));
}

float peak(const Signal& s) {
    float p = 0.0f;
    for (float x : s)
        p = std::max(p, std::abs(x));
    return p;
}

// Level of one frequency (with a Hann window).
double levelAt(const Signal& s, double hz, double from, double to) {
    const auto a = static_cast<std::size_t>(from * kRate), b = static_cast<std::size_t>(to * kRate);
    double re = 0.0, im = 0.0;
    for (std::size_t i = a; i < b; ++i) {
        const double window = 0.5 - 0.5 * std::cos(6.283185307 * static_cast<double>(i - a) / static_cast<double>(b - a));
        const double t = 6.283185307 * hz * static_cast<double>(i) / kRate;
        re += window * s[i] * std::cos(t);
        im += window * s[i] * std::sin(t);
    }
    return 4.0 * std::hypot(re, im) / static_cast<double>(b - a);
}

double brightness(const Signal& s) { // average frequency of the energy, roughly
    double slope = 0.0, energy = 0.0;
    for (std::size_t i = 1; i < s.size(); ++i) {
        slope += std::pow(static_cast<double>(s[i]) - s[i - 1], 2);
        energy += static_cast<double>(s[i]) * s[i];
    }
    return std::sqrt(slope / energy) * kRate / 6.2832;
}

struct Plain { // striker and body only
    SynthPatch patch;
    std::uint16_t strike, finger, striker, body, output;

    explicit Plain(NodeType type) {
        strike = patch.addNode(NodeType::Strike);
        finger = patch.addNode(NodeType::Finger);
        striker = patch.addNode(NodeType::Striker);
        body = patch.addNode(type);
        output = patch.addNode(NodeType::Output);
        patch.set(striker, param::striker::Position, 0.0f);
        patch.set(body, param::body::Tension, 0.0f);
        patch.set(body, param::body::Pitch, 200.0f);
        link(strike, 0, striker);
        link(finger, 0, striker, param::striker::Position);
        link(striker, 0, body);
        link(body, 0, output);
    }
    void link(int from, int out, int to, int toParam = 0, float amount = 1.0f) {
        std::string error;
        INFO(error);
        REQUIRE(patch.connect({static_cast<std::uint16_t>(from), static_cast<std::uint8_t>(out),
                               static_cast<std::uint16_t>(to), static_cast<std::uint8_t>(toParam), amount}, error));
    }
};

} // namespace

TEST_CASE("Synth patch: only sensible links are allowed") {
    Plain p(NodeType::Head);
    const auto filter = p.patch.addNode(NodeType::Filter);
    const auto drive = p.patch.addNode(NodeType::Drive);
    std::string error;
    auto refused = [&](PatchLink l) {
        error.clear();
        return !p.patch.connect(l, error) && !error.empty();
    };
    CHECK(refused({p.strike, 0, p.body}));        // a hit needs a striker
    CHECK(refused({p.striker, 0, filter}));       // can't touch a filter
    CHECK(refused({p.striker, 0, p.body}));       // already touches it
    CHECK(refused({p.body, 0, p.striker}));       // sound into a striker
    CHECK(refused({p.finger, 0, p.striker, 2}));  // already linked
    CHECK(refused({p.finger, 0, p.striker, 99}));
    CHECK(refused({p.finger, 5, p.striker, 1}));
    CHECK(refused({99, 0, p.striker, 1}));
    CHECK(p.patch.connect({filter, 0, drive}, error));
    CHECK(refused({drive, 0, filter})); // a circle

    while (p.patch.addNode(NodeType::Random) != 0) {}
    CHECK(p.patch.nodes.size() == kMaxPatchNodes);

    p.patch.removeNode(p.striker);
    CHECK(p.patch.findNode(p.striker) == nullptr);
    CHECK(std::none_of(p.patch.links.begin(), p.patch.links.end(), [&](const PatchLink& l) { return l.to == p.striker; }));

    SynthPatch broken = Plain(NodeType::Bar).patch;
    broken.links.push_back({broken.nodes.back().id, 0, broken.nodes.front().id});
    CHECK(compilePatch(broken, error) == nullptr);
}

TEST_CASE("Synth: settings convert to real units and back") {
    Plain p(NodeType::Head);
    p.patch.set(p.body, param::body::Pitch, 440.0f);
    CHECK(p.patch.get(p.body, param::body::Pitch) == doctest::Approx(440.0).epsilon(0.001));
    for (int t = 0; t < static_cast<int>(NodeType::Count); ++t)
        for (const ParamInfo& info : nodeInfo(static_cast<NodeType>(t)).params) {
            INFO(nodeInfo(static_cast<NodeType>(t)).name, " ", info.name);
            CHECK(info.toValue(info.toNormalised(info.initial)) == doctest::Approx(info.initial).epsilon(0.001));
        }
}

TEST_CASE("Head: modes of an ideal drum, and a centre strike excites only the symmetric ones") {
    Plain p(NodeType::Head);
    p.patch.set(p.body, param::body::Decay, 5.0f);
    p.patch.set(p.body, param::body::HighDamping, 0.0f);
    p.patch.set(p.striker, param::striker::Hardness, 0.8f);
    p.patch.set(p.striker, param::striker::Weight, 5.0f);
    Player centre(p.patch), off(p.patch);
    centre.params.controls.position = 0.5f;
    off.params.controls.position = 0.2f;
    const Signal a = centre.hit(0.7f, 1.2), b = off.hit(0.7f, 1.2);
    // Frequencies of a membrane relative to its lowest: Bessel function zeros.
    const double first = levelAt(a, 200.0, 0.1, 1.1);
    for (double ratio : {2.2954, 3.5985}) // circles only
        CHECK(levelAt(a, 200.0 * ratio, 0.1, 1.1) > 0.1 * first);
    for (double ratio : {1.5933, 2.1355, 2.6531, 2.9173}) {
        CHECK(levelAt(a, 200.0 * ratio, 0.1, 1.1) < 0.001 * first);
        CHECK(levelAt(b, 200.0 * ratio, 0.1, 1.1) > 0.02 * levelAt(b, 200.0, 0.1, 1.1));
    }
}

TEST_CASE("Head: the centre can be anywhere on the strip") {
    auto sideMode = [](float centre, float position) {
        Plain p(NodeType::Head);
        p.patch.set(p.body, param::body::Centre, centre);
        Player player(p.patch);
        player.params.controls.position = position;
        const Signal s = player.hit(0.7f, 0.6);
        return levelAt(s, 200.0 * 1.5933, 0.05, 0.55) / levelAt(s, 200.0, 0.05, 0.55);
    };
    CHECK(sideMode(0.0f, 0.001f) < 0.01);
    CHECK(sideMode(1.0f, 1.0f) < 0.01);
    CHECK(sideMode(0.3f, 0.3f) < 0.001);
    CHECK(sideMode(0.0f, 0.5f) > 0.1);
}

TEST_CASE("Decay time is what the setting says, within 5%") {
    for (NodeType type : {NodeType::Head, NodeType::Bar})
        for (float seconds : {0.4f, 2.0f}) {
            Plain p(type);
            p.patch.set(p.body, param::body::Decay, seconds);
            p.patch.set(p.body, param::body::HighDamping, 1.0f); // so only the lowest mode is left
            Player player(p.patch);
            player.params.controls.position = 0.5f;
            const Signal s = player.hit(0.8f, seconds);
            const double t1 = 0.35 * seconds, t2 = 0.75 * seconds, w = 0.05;
            const double dB = 20.0 * std::log10(rms(s, t1, t1 + w) / rms(s, t2, t2 + w));
            CHECK(60.0 * (t2 - t1) / dB == doctest::Approx(seconds).epsilon(0.05));
        }
}

TEST_CASE("Bar: tuned like a marimba, and silent fundamental when struck on its node") {
    Plain p(NodeType::Bar);
    p.patch.set(p.striker, param::striker::Hardness, 0.7f);
    Player middle(p.patch), node(p.patch);
    middle.params.controls.position = 0.5f;
    node.params.controls.position = 0.2242f;
    const Signal a = middle.hit(0.8f, 1.0), b = node.hit(0.8f, 1.0);
    CHECK(levelAt(a, 800.0, 0.02, 0.5) < 0.01 * levelAt(a, 200.0, 0.02, 0.5)); // still in the middle
    CHECK(levelAt(b, 800.0, 0.02, 0.5) > 2.0 * levelAt(b, 200.0, 0.02, 0.5));
    CHECK(levelAt(b, 200.0, 0.02, 0.5) < 0.02 * levelAt(a, 200.0, 0.02, 0.5));
}

TEST_CASE("Harder strikers and harder strikes are brighter; velocity is louder") {
    auto strike = [](float hardness, float velocity) {
        Plain p(NodeType::Head);
        p.patch.set(p.striker, param::striker::Hardness, hardness);
        Player player(p.patch);
        return player.hit(velocity, 0.1);
    };
    const Signal soft = strike(0.2f, 0.8f), medium = strike(0.5f, 0.8f), hard = strike(0.9f, 0.8f);
    CHECK(brightness(soft) < brightness(medium));
    CHECK(brightness(medium) < brightness(hard));
    CHECK(brightness(strike(0.5f, 0.2f)) < brightness(strike(0.5f, 1.0f)));
    float last = 0.0f;
    for (float v : {0.1f, 0.3f, 0.6f, 1.0f}) {
        const float p = peak(strike(0.5f, v));
        CHECK(p > last);
        last = p;
    }
}

TEST_CASE("Hand drum: deep in the centre, bright at the edge, wherever the centre is") {
    for (float centre : {0.5f, 0.0f, 1.0f}) {
        SynthPatch patch = makeHandDrum();
        patch.set(patch.findType(NodeType::Head)->id, param::body::Centre, centre);
        Player a(patch), b(patch);
        a.params.controls.position = std::max(0.001f, centre);
        b.params.controls.position = centre < 0.5f ? 0.95f : 0.05f;
        const Signal deep = a.hit(0.8f, 0.3), bright = b.hit(0.8f, 0.3);
        CHECK(brightness(bright) > 1.5 * brightness(deep));
        CHECK(levelAt(deep, 80.0, 0.0, 0.3) > 1.5 * levelAt(bright, 80.0, 0.0, 0.3));
    }
}

TEST_CASE("A finger position that arrives after the strike ends in the same sound") {
    for (SynthPatch patch : {makeHandDrum(), makeMarimba(), Plain(NodeType::Head).patch}) {
        // Two things can't be put right afterwards: the hardness of the strike (Edge setting), and
        // the pitch bend so far (Tension), which leaves the waves shifted but sounding the same.
        patch.set(patch.findType(NodeType::Striker)->id, param::striker::Edge, 0.0f);
        if (const PatchNode* head = patch.findType(NodeType::Head))
            patch.set(head->id, param::body::Tension, 0.0f);
        Player early(patch), late(patch), never(patch);
        early.params.controls.position = 0.15f;
        late.params.controls.position = never.params.controls.position = 0.45f;
        Signal a, b, c;
        for (Player* p : {&early, &late, &never})
            p->program->strike(0.8f);
        late.render(b, 288); // 6 ms
        late.params.controls.position = 0.15f;
        early.render(a, 24000);
        late.render(b, 24000 - 288);
        never.render(c, 24000);
        auto difference = [&a](const Signal& other) {
            double sum = 0.0;
            for (std::size_t i = 960; i < a.size(); ++i) // from 20 ms on
                sum += std::pow(static_cast<double>(other[i]) - a[i], 2);
            return std::sqrt(sum / static_cast<double>(a.size() - 960)) / rms(a, 0.02, 0.5);
        };
        // Not exactly the same, because the surface gave way differently under the striker.
        CHECK(difference(b) < 0.3);
        CHECK(difference(b) < 0.4 * difference(c));
    }
}

TEST_CASE("A resting hand shortens the sound, and lets modes ring that are still under it") {
    for (const SynthPatch& patch : {makeHandDrum(), makeMarimba()}) {
        Player open(patch), muted(patch);
        muted.params.controls.handAmount = 0.8f;
        const Signal a = open.hit(0.8f, 0.6), b = muted.hit(0.8f, 0.6);
        CHECK(rms(b, 0.3, 0.5) < 0.1 * rms(a, 0.3, 0.5));
        // Muting a drum that is already ringing.
        Player later(patch);
        Signal c = later.hit(0.8f, 0.2);
        later.params.controls.handAmount = 0.8f;
        later.render(c, 24000);
        CHECK(rms(c, 0.4, 0.5) < 0.1 * rms(a, 0.4, 0.5));
    }
    // Touching a bar in the middle leaves its second mode, which doesn't move there.
    Plain p(NodeType::Bar);
    const auto hand = p.patch.addNode(NodeType::MutingHand);
    p.patch.set(hand, param::hand::Amount, 1.0f);
    p.patch.set(hand, param::hand::Width, 0.0f);
    p.link(hand, 0, p.body);
    Player player(p.patch);
    player.params.controls.position = 0.95f;
    const Signal s = player.hit(0.8f, 0.5);
    CHECK(levelAt(s, 800.0, 0.15, 0.4) > 20.0 * levelAt(s, 200.0, 0.15, 0.4));
}

TEST_CASE("Pad pitch, side motion and tension") {
    Plain p(NodeType::Head);
    Player octave(p.patch);
    octave.params.semitones = 12.0f;
    const Signal s = octave.hit(0.6f, 0.6);
    CHECK(levelAt(s, 400.0, 0.1, 0.5) > 20.0 * levelAt(s, 200.0, 0.1, 0.5));

    Player left(makeHandDrum()), right(makeHandDrum());
    left.params.controls.side = -1.0f;
    right.params.controls.side = 1.0f;
    CHECK(rms(left.hit(0.8f, 0.5), 0.3, 0.5) < 0.2 * rms(right.hit(0.8f, 0.5), 0.3, 0.5));

    // Tension: a hard strike starts sharp and settles; counted from the waves in the first 60 ms.
    p.patch.set(p.body, param::body::Tension, 5.0f);
    p.patch.set(p.body, param::body::HighDamping, 1.0f);
    p.patch.set(p.striker, param::striker::Hardness, 0.2f);
    auto waves = [&p](float velocity) {
        Player player(p.patch);
        player.params.controls.position = 0.5f;
        const Signal x = player.hit(velocity, 0.12);
        int count = 0;
        for (std::size_t i = 961; i < x.size(); ++i)
            count += x[i - 1] < 0.0f && x[i] >= 0.0f;
        return count;
    };
    CHECK(waves(1.0f) > waves(0.1f));
}

TEST_CASE("Any settings stay stable") {
    std::mt19937 random(1);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (double rate : {44100.0, 48000.0, 96000.0})
        for (int round = 0; round < 60; ++round) {
            const bool alone = round % 3 == 0; // without a tube, which can go on collecting sound
            SynthPatch patch = alone ? Plain(round % 2 ? NodeType::Head : NodeType::Bar).patch
                                     : round % 3 == 1 ? makeHandDrum() : makeMarimba();
            for (PatchNode& n : patch.nodes)
                if (n.type != NodeType::Output)
                    for (float& v : n.params)
                        v = unit(random) < 0.3f ? std::round(unit(random)) : unit(random); // extremes too
            Player player(patch, rate);
            Signal out;
            for (int block = 0; block < 60; ++block) {
                player.params.controls = {unit(random), unit(random), unit(random), unit(random), unit(random),
                                          2.0f * unit(random) - 1.0f};
                if (block < 20 && block % 3 == 0)
                    player.program->strike(1.0f);
                player.render(out, 1 + static_cast<int>(unit(random) * 400.0f));
            }
            const float loudest = peak(out);
            Signal rest;
            player.render(rest, static_cast<int>(rate));
            out.insert(out.end(), rest.begin(), rest.end());
            REQUIRE(std::all_of(out.begin(), out.end(), [](float x) { return std::isfinite(x); }));
            CHECK(peak(rest) <= (alone ? 1.1f : 5.0f) * loudest); // nothing grows once the strikes stop
        }
}

TEST_CASE("Falls asleep when silent, and stops without a click") {
    Player player(makeHandDrum());
    player.hit(1.0f, 8.0);
    CHECK_FALSE(player.program->active());
    Signal s = player.hit(1.0f, 0.1);
    player.program->fadeOut(240);
    player.render(s, 960);
    CHECK_FALSE(player.program->active());
    CHECK(s.back() == 0.0f);
    float jump = 0.0f;
    for (std::size_t i = 4800; i < s.size(); ++i)
        jump = std::max(jump, std::abs(s[i] - s[i - 1]));
    CHECK(jump < 0.05f);
}

TEST_CASE("Editing while it rings carries on smoothly") {
    SynthPatch patch = makeHandDrum();
    Player player(patch);
    Signal s = player.hit(0.8f, 0.1);
    float before = 0.0f;
    for (std::size_t i = 2400; i < s.size(); ++i)
        before = std::max(before, std::abs(s[i] - s[i - 1]));
    patch.set(patch.findType(NodeType::Head)->id, param::body::Pitch, 140.0f);
    auto next = compiled(patch);
    next->adopt(*player.program);
    player.program = std::move(next);
    const std::size_t edit = s.size();
    player.render(s, 9600);
    float after = 0.0f;
    for (std::size_t i = edit; i < s.size(); ++i)
        after = std::max(after, std::abs(s[i] - s[i - 1]));
    CHECK(after < 1.3f * before);
    CHECK(rms(s, 0.12, 0.2) > 0.3 * rms(s, 0.05, 0.1));
}

TEST_CASE("Force input: a measured push plays the drum") {
    Plain p(NodeType::Head);
    const auto input = p.patch.addNode(NodeType::ForceInput);
    p.link(input, 0, p.body);
    Player player(p.patch);
    Signal s;
    player.render(s, 100);
    CHECK(peak(s) == 0.0f);
    std::vector<float> force(4800, 0.0f);
    player.params.force = force.data();
    player.render(s, 4800);
    CHECK_FALSE(player.program->active()); // a mallet in the air costs nothing
    for (int i = 0; i < 96; ++i)
        force[static_cast<std::size_t>(i)] = 30.0f * static_cast<float>(std::sin(3.14159 * i / 96.0));
    s.clear();
    player.render(s, 4800);
    CHECK(peak(s) > 0.01f);
    CHECK(levelAt(s, 200.0, 0.02, 0.1) > 0.005);
}

TEST_CASE("Preset loudness") {
    for (const SynthPatch& patch : {makeHandDrum(), makeMarimba()})
        for (float position : {0.1f, 0.3f, 0.5f}) {
            Player player(patch);
            player.params.controls.position = position;
            const float p = peak(player.hit(1.0f, 1.0));
            INFO(patch.name, " at ", position, ": ", p);
            CHECK(p > 0.3f);
            CHECK(p < 1.3f);
        }
}

TEST_CASE("Engine: pads switch between samples and instruments") {
    Engine engine;
    engine.prepare(kRate);
    auto program = compiled(makeMarimba());
    std::vector<float> l(480), r(480);
    auto send = [&](const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); };
    send(cmd::noteOn(0, 1.0f));
    engine.process(l.data(), r.data(), 480);
    CHECK(peak(l) == 0.0f); // nothing on the pad
    send(cmd::setPadProgram(0, program.get()));
    send(cmd::padControl(0, kPositionControl, 0.5f));
    send(cmd::noteOn(0, 1.0f));
    for (int i = 0; i < 4; ++i)
        engine.process(l.data(), r.data(), 480);
    CHECK(peak(l) > 0.05f);
    CHECK(engine.activeVoiceCount() == 1);

    // Taking it away must not click.
    const float last = l.back();
    send(cmd::setPadProgram(0, nullptr));
    engine.process(l.data(), r.data(), 480);
    program.reset();
    CHECK(std::abs(l.front() - last) < 0.1f * std::abs(last) + 0.01f);
    CHECK(std::abs(l.back()) < 0.01f);
    CHECK(engine.activeVoiceCount() == 0);
}
