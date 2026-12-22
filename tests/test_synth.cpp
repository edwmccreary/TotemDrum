// The percussion synthesizer: checks its physics, not just that it makes a sound.

#include "totem/engine/Engine.h"
#include "totem/engine/synth/InstrumentView.h"
#include "totem/engine/synth/SynthPatch.h"
#include "totem/engine/synth/SynthProgram.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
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
    for (SynthPatch patch : {makeHandDrum(), makeMarimba(), makeTablaDayan(), makeTablaBayan(), Plain(NodeType::Head).patch}) {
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
    for (const SynthPatch& patch : {makeHandDrum(), makeMarimba(), makeTablaDayan(), makeTablaBayan(), makeSnare()}) {
        INFO(patch.name);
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

TEST_CASE("Tabla dayan: overtones on whole multiples, and a resting finger takes out the lowest") {
    const double f = 293.66;
    Player open(makeTablaDayan());
    open.params.controls.position = 0.8f; // between the patch and the rim: every mode
    const Signal a = open.hit(0.8f, 0.7);
    for (int n : {2, 3, 4}) {
        INFO("harmonic ", n);
        CHECK(levelAt(a, n * f, 0.1, 0.6) > 5.0 * levelAt(a, (n + 0.5) * f, 0.1, 0.6));
    }
    // Na: a finger resting halfway out dampens the lowest mode much more than the ones above.
    Player na(makeTablaDayan());
    na.params.controls.position = 0.97f;
    na.params.controls.handPosition = 0.72f;
    na.params.controls.handAmount = 0.5f;
    Player tin(makeTablaDayan());
    tin.params.controls.position = 0.97f;
    const Signal b = na.hit(0.8f, 0.5), c = tin.hit(0.8f, 0.5);
    auto lowestShare = [f](const Signal& s) {
        double above = 0.0;
        for (int n = 2; n <= 5; ++n)
            above += levelAt(s, n * f, 0.05, 0.4);
        return levelAt(s, f, 0.05, 0.4) / above;
    };
    MESSAGE("dayan lowest share, finger resting: ", lowestShare(b), ", open: ", lowestShare(c));
    CHECK(lowestShare(b) < 0.5 * lowestShare(c));
}

TEST_CASE("Tabla bayan: pressing the pad bends the pitch up while it rings") {
    const double f = 98.0, fifth = 98.0 * std::pow(2.0, 7.0 / 12.0);
    Player loose(makeTablaBayan()), pressed(makeTablaBayan());
    loose.params.controls.position = pressed.params.controls.position = 0.6f;
    Signal a = loose.hit(0.7f, 0.2), b = pressed.hit(0.7f, 0.2);
    pressed.params.controls.pressure = 1.0f; // after the strike, as the palm presses in
    loose.render(a, 24000);
    pressed.render(b, 24000);
    MESSAGE("bayan at ", f, " Hz: ", levelAt(a, f, 0.35, 0.7), " vs ", levelAt(a, fifth, 0.35, 0.7),
            "; pressed: ", levelAt(b, f, 0.35, 0.7), " vs ", levelAt(b, fifth, 0.35, 0.7));
    CHECK(levelAt(a, f, 0.35, 0.7) > 5.0 * levelAt(a, fifth, 0.35, 0.7));
    CHECK(levelAt(b, fifth, 0.35, 0.7) > 5.0 * levelAt(b, f, 0.35, 0.7));
}

TEST_CASE("Snare: the wires buzz while the skin rings, and stop with it") {
    SynthPatch quiet = makeSnare();
    for (PatchLink& l : quiet.links)
        if (l.from == quiet.findType(NodeType::Rattle)->id)
            l.amount = 0.0f;
    Player with(makeSnare()), without(quiet);
    with.params.controls.position = without.params.controls.position = 0.4f;
    const Signal a = with.hit(0.8f, 0.4), b = without.hit(0.8f, 0.4);
    MESSAGE("snare brightness with wires ", brightness(a), " Hz, without ", brightness(b), " Hz");
    CHECK(brightness(a) > 2.0 * brightness(b));
    // A hand laid on the skin stops the buzz too.
    Player muted(makeSnare());
    muted.params.controls.position = 0.4f;
    Signal c = muted.hit(0.8f, 0.05);
    muted.params.controls.handAmount = 1.0f;
    muted.render(c, static_cast<int>(0.35 * kRate));
    MESSAGE("snare 0.2-0.4 s: ringing ", rms(a, 0.2, 0.4), ", muted ", rms(c, 0.2, 0.4));
    CHECK(rms(c, 0.2, 0.4) < 0.1 * rms(a, 0.2, 0.4));
}

// Without the sound of one node.
SynthPatch without(SynthPatch patch, std::uint16_t node) {
    for (PatchLink& l : patch.links)
        if (l.from == node)
            l.amount = 0.0f;
    return patch;
}

TEST_CASE("Cymbal: a dense, inharmonic set of modes, the edge moving most") {
    std::array<float, synth::kMaxModes> edge{}, bell{};
    synth::modeShapesAt(NodeType::Cymbal, 1.0f, edge.data());
    synth::modeShapesAt(NodeType::Cymbal, 0.05f, bell.data());
    double atEdge = 0.0, atBell = 0.0;
    for (std::size_t k = 0; k < edge.size(); ++k) {
        atEdge += edge[k] * edge[k];
        atBell += bell[k] * bell[k];
    }
    CHECK(atEdge > 4.0 * atBell);
    CHECK(synth::modeCount(NodeType::Cymbal) == synth::kMaxModes);
    CHECK(synth::stripRadius(NodeType::Cymbal) == 1.0f);
    // Plays from about the pitch to 30 times it.
    Player player(makeHiHat());
    player.params.controls.position = 0.8f;
    player.params.controls.pedalLift = 1.0f; // open
    const Signal s = player.hit(0.8f, 0.5);
    MESSAGE("open hi-hat brightness ", brightness(s), " Hz");
    CHECK(brightness(s) > 3000.0);
}

TEST_CASE("Hi-hat: open rings, closed is a short tick, and half open sizzles") {
    auto play = [](float lift, bool withSizzle = true) { // how far the foot is lifted
        SynthPatch patch = makeHiHat();
        if (!withSizzle)
            patch = without(patch, patch.findType(NodeType::Stop)->id);
        Player player(patch);
        player.params.controls.position = 0.7f;
        player.params.controls.pedalLift = lift;
        return player.hit(0.8f, 1.0);
    };
    const Signal open = play(1.0f), half = play(0.7f), closed = play(0.0f); // closed: the foot resting
    MESSAGE("hi-hat peak open ", peak(open), ", half ", peak(half), ", closed ", peak(closed));
    MESSAGE("hi-hat 0.15-0.4 s: open ", rms(open, 0.15, 0.4), ", half ", rms(half, 0.15, 0.4), ", closed ",
            rms(closed, 0.15, 0.4));
    MESSAGE("hi-hat 0-0.05 s: open ", rms(open, 0.0, 0.05), ", half ", rms(half, 0.0, 0.05), ", closed ",
            rms(closed, 0.0, 0.05));
    CHECK(rms(closed, 0.15, 0.4) < 0.05 * rms(open, 0.15, 0.4));
    CHECK(rms(closed, 0.0, 0.05) > 0.1 * rms(open, 0.0, 0.05)); // still a clear tick
    CHECK(peak(closed) > 0.1f);
    // Half open, the cymbals beat against each other: that is most of what is heard early on.
    const Signal quiet = play(0.7f, false);
    MESSAGE("half open 0-0.1 s with the clash ", rms(half, 0.0, 0.1), ", without ", rms(quiet, 0.0, 0.1),
            "; brightness ", brightness(half), " vs open ", brightness(open));
    CHECK(rms(half, 0.0, 0.1) > 1.3 * rms(quiet, 0.0, 0.1));
    CHECK(rms(half, 0.15, 0.4) < rms(open, 0.15, 0.4)); // and it dies sooner than open
}

TEST_CASE("Hi-hat: closed falls silent, in every variant") {
    // Pressed together, the cymbal is held bent: that is not ringing, and must not keep making noise.
    for (const SynthPatch& patch : {makeHiHat()})
        for (float pedal : {0.3f, 0.0f}) { // lifted a little, and resting
            Player open(patch);
            open.params.controls.position = 0.7f;
            open.params.controls.pedalLift = 1.0f;
            const Signal ringing = open.hit(0.8f, 1.0);
            Player player(patch);
            player.params.controls.position = 0.7f;
            player.params.controls.pedalLift = pedal;
            const Signal closed = player.hit(0.8f, 2.0);
            INFO(patch.name, " pedal ", pedal, ": 1.5-2 s ", rms(closed, 1.5, 2.0), ", open 0.15-0.4 s ",
                 rms(ringing, 0.15, 0.4));
            MESSAGE(patch.name, " pedal ", pedal, ": 1-1.5 s ", rms(closed, 1.0, 1.5), ", 1.5-2 s ", rms(closed, 1.5, 2.0));
            CHECK(rms(closed, 1.5, 2.0) < 0.001 * rms(ringing, 0.15, 0.4));
        }
}

TEST_CASE("Hi-hat: the pedal claps the cymbals together, louder the quicker") {
    auto press = [](double seconds) { // from open to closed, the finger pushing the foot down
        Player player(makeHiHat());
        Signal s;
        player.params.controls.pedalLift = 1.0f;
        player.program->wake();
        player.render(s, static_cast<int>(0.05 * kRate)); // open
        s.clear();
        const int steps = std::max(1, static_cast<int>(seconds * 1000.0));
        for (int i = 1; i <= steps; ++i) {
            player.params.controls.pedalLift = std::max(0.001f, 1.0f - static_cast<float>(i) / static_cast<float>(steps));
            player.program->wake();
            player.render(s, static_cast<int>(kRate / 1000.0));
        }
        player.render(s, static_cast<int>(0.3 * kRate));
        return s;
    };
    const Signal stomp = press(0.0), slow = press(0.4);
    MESSAGE("chick peak: stomped ", peak(stomp), ", pressed slowly ", peak(slow));
    CHECK(peak(stomp) > 0.1f);
    CHECK(peak(slow) < 0.5f * peak(stomp));
    // Lifting the foot again makes next to nothing.
    Player player(makeHiHat());
    Signal s;
    player.program->wake();
    player.render(s, static_cast<int>(0.05 * kRate));
    player.render(s, static_cast<int>(0.5 * kRate)); // the foot resting: closed
    s.clear();
    player.params.controls.pedalLift = 1.0f;
    player.program->wake();
    player.render(s, static_cast<int>(0.2 * kRate));
    MESSAGE("opening peak ", peak(s));
    CHECK(peak(s) < 0.3f * peak(stomp));
}

TEST_CASE("Hi-hat: the foot rests on the pedal; let go, it drops back and the cymbals close with a chick") {
    auto footDown = [](SynthProgram& program) {
        InstrumentView view;
        program.fillView(view);
        for (int i = 0; i < view.nodeCount; ++i)
            if (view.nodes[static_cast<std::size_t>(i)].type == NodeType::Pedal)
                return view.nodes[static_cast<std::size_t>(i)].control[0];
        FAIL("no Pedal node");
        return 0.0f;
    };
    Player player(makeHiHat());
    Signal s;
    player.program->wake();
    player.render(s, 480);
    CHECK(footDown(*player.program) == 1.0f); // no finger: the foot resting, the hat closed
    player.params.controls.pedalLift = 1.0f;  // a finger lifts it all the way
    player.program->wake();
    player.render(s, static_cast<int>(0.3 * kRate));
    CHECK(footDown(*player.program) == 0.0f);
    s.clear();
    player.params.controls.pedalLift = 0.0f; // let go
    player.program->wake();
    // It falls under its own weight, faster and faster: a quarter of the way in half its Drop
    // (0.12 s), all the way in the Drop.
    std::vector<float> down;
    for (int ms = 0; ms < 300; ++ms) {
        player.render(s, static_cast<int>(kRate / 1000.0));
        down.push_back(footDown(*player.program));
    }
    MESSAGE("the foot falling: 30 ms ", down[29], ", 60 ms ", down[59], ", 90 ms ", down[89], ", 120 ms ", down[119]);
    CHECK(down[59] == doctest::Approx(0.25).epsilon(0.1));
    CHECK(down[59] - down[29] < down[89] - down[59]); // gathering speed
    CHECK(down[125] == 1.0f);
    // The cymbals meet partway down, the foot falling fast, and carried by their weight press on
    // into each other: a chick, not at once.
    std::size_t loudest = 0;
    for (std::size_t i = 0; i < s.size(); ++i)
        if (std::abs(s[i]) > std::abs(s[loudest]))
            loudest = i;
    MESSAGE("the chick: peak ", peak(s), " at ", 1000.0 * static_cast<double>(loudest) / kRate, " ms");
    CHECK(peak(s) > 0.03f);
    CHECK(static_cast<double>(loudest) / kRate > 0.07);
    // Lifted less, it falls less far and closes softer.
    auto letGo = [](float lift) {
        Player p(makeHiHat());
        Signal out;
        p.params.controls.pedalLift = lift;
        p.program->wake();
        p.render(out, static_cast<int>(0.3 * kRate));
        out.clear();
        p.params.controls.pedalLift = 0.0f;
        p.program->wake();
        p.render(out, static_cast<int>(0.3 * kRate));
        return peak(out);
    };
    MESSAGE("let go from all the way up ", letGo(1.0f), ", 0.9 ", letGo(0.9f), ", 0.8 ", letGo(0.8f));
    CHECK(letGo(0.8f) < letGo(0.9f));
    CHECK(letGo(0.9f) < letGo(1.0f));
}

TEST_CASE("Hi-hat: closed, the foot resting, it goes quiet and wakes without a chick") {
    Player slept(makeHiHat());
    slept.params.controls.position = 0.7f;
    Signal s;
    slept.hit(0.8f, 1.0);
    CHECK_FALSE(slept.program->active()); // the closed hat let the pad sleep
    const Signal again = slept.hit(0.8f, 0.3);
    Player fresh(makeHiHat());
    fresh.params.controls.position = 0.7f;
    const Signal first = fresh.hit(0.8f, 0.3);
    MESSAGE("closed hit after sleeping: peak ", peak(again), ", 0-0.1 s ", rms(again, 0.0, 0.1), "; the first: peak ",
            peak(first), ", ", rms(first, 0.0, 0.1));
    CHECK(peak(again) < 1.2f * peak(first));
    CHECK(rms(again, 0.0, 0.1) == doctest::Approx(rms(first, 0.0, 0.1)).epsilon(0.2));
}

// The strongest frequency between lo and hi Hz, from `from` to `to` seconds.
double strongestBetween(const Signal& s, double lo, double hi, double from, double to) {
    double best = lo, level = 0.0;
    for (double hz = lo; hz <= hi; hz += 0.5)
        if (const double l = levelAt(s, hz, from, to); l > level) {
            level = l;
            best = hz;
        }
    return best;
}

TEST_CASE("Kick: a hard hit starts sharp and settles; rock is short, jazz rings") {
    auto play = [](const SynthPatch& patch, float velocity, float position = 0.0f, float pressure = 0.0f) {
        Player player(patch);
        player.params.controls.position = position;
        player.params.controls.pressure = pressure;
        return player.hit(velocity, 1.0);
    };
    for (const SynthPatch& patch : {makeRockKick(), makeJazzKick()}) {
        INFO(patch.name);
        const Signal hard = play(patch, 1.0f), soft = play(patch, 0.2f);
        const double early = strongestBetween(hard, 40.0, 120.0, 0.0, 0.08);
        const double late = strongestBetween(hard, 40.0, 120.0, 0.2, 0.5);
        const double gentle = strongestBetween(soft, 40.0, 120.0, 0.0, 0.08);
        MESSAGE(patch.name, ": hard starts at ", early, " Hz, settles at ", late, " Hz; soft starts at ", gentle, " Hz");
        CHECK(early > gentle + 1.0); // the head stretched by a hard hit
        // Off-centre: more of the head's first overtone (the one with a still line through the centre,
        // about 1.59 x the pitch) against its fundamental, unless a pillow lies where it moves.
        // The fundamental stays strong: the heavy beater hands over its push wherever it lands.
        auto overtone = [&](const Signal& s) {
            const double f = strongestBetween(s, 40.0, 120.0, 0.02, 0.2);
            return levelAt(s, strongestBetween(s, 1.45 * f, 1.75 * f, 0.02, 0.2), 0.02, 0.2) / levelAt(s, f, 0.02, 0.2);
        };
        const Signal centre = play(patch, 0.8f, 0.0f), edge = play(patch, 0.8f, 1.0f);
        MESSAGE("first overtone vs fundamental: centre ", overtone(centre), ", off-centre ", overtone(edge));
        const auto hands = std::count_if(patch.nodes.begin(), patch.nodes.end(),
                                         [](const PatchNode& n) { return n.type == NodeType::MutingHand; });
        if (hands == 1) // only the hand that buries the beater: no pillow
            CHECK(overtone(edge) > 10.0 * overtone(centre));
        // Burying the beater chokes the ring.
        const Signal open = play(patch, 0.8f, 0.1f), buried = play(patch, 0.8f, 0.1f, 1.0f);
        MESSAGE("0.15-0.4 s: open ", rms(open, 0.15, 0.4), ", buried ", rms(buried, 0.15, 0.4));
        CHECK(rms(buried, 0.15, 0.4) < 0.3 * rms(open, 0.15, 0.4));
    }
    // A rock kick: a low thump, gone quickly. A jazz kick: higher, and it rings on.
    const Signal rock = play(makeRockKick(), 0.8f), jazz = play(makeJazzKick(), 0.8f);
    const double rockPitch = strongestBetween(rock, 40.0, 120.0, 0.0, 0.2);
    const double jazzPitch = strongestBetween(jazz, 40.0, 120.0, 0.0, 0.2);
    MESSAGE("pitch rock ", rockPitch, " Hz, jazz ", jazzPitch, " Hz; 0.3-0.6 s vs peak: rock ",
            rms(rock, 0.3, 0.6) / peak(rock), ", jazz ", rms(jazz, 0.3, 0.6) / peak(jazz));
    CHECK(rockPitch > 48.0);
    CHECK(rockPitch < 68.0);
    CHECK(jazzPitch > 72.0);
    CHECK(jazzPitch < 95.0);
    CHECK(rms(rock, 0.3, 0.6) / peak(rock) < 0.25 * rms(jazz, 0.3, 0.6) / peak(jazz));
}

// Plays with the side motion following side(t), sent every 64 samples as the hardware would.
template <class Side>
Signal shaken(Player& player, double seconds, Side side) {
    Signal out;
    const int blocks = static_cast<int>(seconds * kRate / 64.0);
    for (int b = 0; b < blocks; ++b) {
        player.params.controls.side = static_cast<float>(side(b * 64.0 / kRate));
        player.program->wake();
        player.render(out, 64);
    }
    return out;
}

TEST_CASE("Tambourine: shaking throws the jingles about, holding it still or moving it gently does not") {
    constexpr double kTwoPi = 6.283185307179586;
    for (const SynthPatch& patch : {makeTambourine(), makeTambourineDouble(), makeTambourineHeadless(), makeTambourineHeadlessDouble()}) {
        INFO(patch.name);
        auto shake = [&](double size, double hz, float pressure = 0.0f) {
            Player player(patch);
            player.params.controls.pressure = pressure;
            return shaken(player, 2.0, [&](double t) { return size * std::sin(kTwoPi * hz * t); });
        };
        const Signal still = shake(0.0, 5.0), slow = shake(0.5, 0.5), gentle = shake(0.3, 5.0), hard = shake(1.0, 5.0);
        const Signal held = shake(1.0, 5.0, 1.0f);
        MESSAGE(patch.name, ": rms still ", rms(still, 0.0, 2.0), ", slow ", rms(slow, 0.0, 2.0), ", gentle ", rms(gentle, 0.0, 2.0),
                ", hard ", rms(hard, 0.0, 2.0), ", hard but held ", rms(held, 0.0, 2.0), "; brightness ", brightness(hard));
        CHECK(peak(still) == 0.0f);
        CHECK(peak(slow) < 1e-4f); // the discs grip their pins
        CHECK(rms(gentle, 0.0, 2.0) > 0.005);
        CHECK(rms(hard, 0.0, 2.0) > 1.4 * rms(gentle, 0.0, 2.0));
        CHECK(rms(held, 0.0, 2.0) < 0.3 * rms(hard, 0.0, 2.0)); // the fingers choke them
        CHECK(brightness(hard) > 4000.0); // metal, not a drum
        CHECK(peak(hard) < 1.3f);
    }
}

TEST_CASE("Tambourine: a hit by the rim jingles more than one in the middle, a harder hit more still") {
    for (const SynthPatch& patch : {makeTambourine(), makeTambourineDouble(), makeTambourineHeadless(), makeTambourineHeadlessDouble()}) {
        INFO(patch.name);
        auto hit = [&](float velocity, float position) {
            Player player(patch);
            player.params.controls.position = position;
            return player.hit(velocity, 0.6);
        };
        const Signal middle = hit(0.8f, 0.0f), rim = hit(0.8f, 1.0f), soft = hit(0.3f, 0.6f), loud = hit(1.0f, 0.6f);
        MESSAGE(patch.name, ": brightness middle ", brightness(middle), ", rim ", brightness(rim), "; peak soft ", peak(soft),
                ", hard ", peak(loud));
        CHECK(rms(rim, 0.0, 0.6) > 1.5 * rms(middle, 0.0, 0.6));
        CHECK(peak(loud) > 3.0f * peak(soft));
        if (patch.findType(NodeType::Head) != nullptr) // the skin's thump is lower than the jingles
            CHECK(brightness(rim) > 1.5 * brightness(middle));
    }
    // Two rows: twice the jingles.
    InstrumentView one, two;
    for (auto [patch, view] : {std::pair{makeTambourine(), &one}, std::pair{makeTambourineDouble(), &two}}) {
        Player player(patch);
        player.hit(0.8f, 0.05);
        player.program->fillView(*view);
    }
    CHECK(one.jingles.id != 0);
    CHECK(one.jingles.rows == 1);
    CHECK(two.jingles.rows == 2);
    CHECK(one.jingles.slots == two.jingles.slots);
    CHECK(std::any_of(one.jingles.hit.begin(), one.jingles.hit.end(), [](float h) { return h > 0.1f; }));
}

TEST_CASE("Tambourine: slots and rows are whole numbers") {
    const NodeInfo& info = nodeInfo(NodeType::Jingles);
    for (int p : {param::jingles::Slots, param::jingles::Rows}) {
        const ParamInfo& setting = info.params[static_cast<std::size_t>(p)];
        INFO(setting.name);
        CHECK(setting.whole);
        for (float n = 0.0f; n <= 1.0f; n += 0.01f) { // anywhere on a strip or slider
            const float value = setting.toValue(n);
            CHECK(value == std::round(value));
        }
        CHECK(setting.toValue(setting.toNormalised(setting.min + 0.4f)) == setting.min); // stored as the nearest count
    }
    CHECK_FALSE(info.params[param::jingles::Gap].whole);
    SynthPatch patch = makeTambourine();
    const auto jingles = patch.findType(NodeType::Jingles)->id;
    patch.set(jingles, param::jingles::Slots, 6.6f);
    CHECK(patch.get(jingles, param::jingles::Slots) == 7.0f);
    Player player(patch);
    InstrumentView view;
    player.hit(0.5f, 0.01);
    player.program->fillView(view);
    CHECK(view.jingles.slots == 7);
}

TEST_CASE("Tambourine: side motion wakes a pad that has gone quiet") {
    Engine engine;
    engine.prepare(kRate);
    auto program = compiled(makeTambourine());
    std::vector<float> l(64), r(64);
    auto send = [&](const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); };
    send(cmd::setPadProgram(0, program.get()));
    for (int i = 0; i < 100; ++i)
        engine.process(l.data(), r.data(), 64);
    float loudest = 0.0f;
    for (int b = 0; b < 2000; ++b) { // shaken at 5 Hz, no strike
        const double t = b * 64.0 / kRate;
        send(cmd::padControl(0, kReleaseTimeControl, static_cast<float>(0.5 + 0.45 * std::sin(6.283185307 * 5.0 * t))));
        std::fill(l.begin(), l.end(), 0.0f);
        engine.process(l.data(), r.data(), 64);
        loudest = std::max(loudest, peak(l));
    }
    CHECK(loudest > 0.05f);
}

// The swing node's Tilt: how far the cymbal leans towards the listener, 1 = 30 degrees.
float tiltOf(SynthProgram& program) {
    InstrumentView view;
    program.fillView(view);
    for (int i = 0; i < view.nodeCount; ++i)
        if (view.nodes[static_cast<std::size_t>(i)].type == NodeType::Swing)
            return view.nodes[static_cast<std::size_t>(i)].control[0];
    FAIL("no Swing node");
    return 0.0f;
}

// The furthest it leans in the next `seconds`, looked at every 10 ms.
float furthestLean(Player& player, double seconds) {
    float most = 0.0f;
    Signal s;
    for (double t = 0.0; t < seconds; t += 0.01) {
        player.render(s, static_cast<int>(0.01 * kRate));
        most = std::max(most, std::abs(tiltOf(*player.program)));
    }
    return most;
}

TEST_CASE("Crash: the bell is clear and darker, the edge crashes and rings on; the medium one rings longer") {
    double sustain[2] = {};
    int i = 0;
    for (const SynthPatch& patch : {makeThinCrash(), makeMediumCrash()}) {
        INFO(patch.name);
        auto hit = [&](float position) {
            Player player(patch);
            player.params.controls.position = position;
            return player.hit(0.8f, 3.5);
        };
        const Signal bell = hit(0.0f), bow = hit(0.5f), edge = hit(0.9f);
        const double loud = rms(edge, 0.0, 0.5);
        sustain[i++] = rms(edge, 2.5, 3.0) / loud;
        MESSAGE(patch.name, ": brightness bell ", brightness(bell), ", bow ", brightness(bow), ", edge ", brightness(edge),
                "; rms bell ", rms(bell, 0.0, 0.5), ", edge ", loud, ", edge at 1 s ", rms(edge, 1.0, 1.2), ", at 2.5 s ",
                rms(edge, 2.5, 3.0));
        CHECK(brightness(bell) < 0.6 * brightness(edge));
        CHECK(rms(bell, 0.0, 0.5) > 0.4 * loud); // as loud as a crash, near enough
        CHECK(rms(bell, 0.0, 0.5) < 2.5 * loud);
        CHECK(rms(edge, 1.0, 1.2) > 0.05 * loud); // a crash rings on
        CHECK(peak(edge) < 1.0f);
    }
    CHECK(sustain[1] > 2.0 * sustain[0]); // the thin one is shorter
}

TEST_CASE("Crash: pressing hard chokes it, the bell too; a light touch only dulls it") {
    for (const SynthPatch& patch : {makeThinCrash(), makeMediumCrash()}) {
        INFO(patch.name);
        auto pressed = [&](float position, float pressure) {
            Player player(patch);
            player.params.controls.position = position;
            const Signal before = player.hit(0.8f, 0.5);
            player.params.controls.pressure = pressure;
            Signal after;
            player.render(after, static_cast<int>(0.6 * kRate));
            return rms(after, 0.2, 0.3) / rms(before, 0.45, 0.5);
        };
        const double free = pressed(0.9f, 0.0f), light = pressed(0.9f, 0.2f), hard = pressed(0.9f, 1.0f);
        const double bell = pressed(0.0f, 1.0f);
        MESSAGE(patch.name, ": 0.2-0.3 s after pressing, of what it was: free ", free, ", light ", light, ", hard ", hard,
                "; the bell held hard ", bell);
        CHECK(hard < 0.01);
        CHECK(bell < 0.05);
        CHECK(light < 0.8 * free);
        CHECK(light > 10.0 * hard);
    }
}

TEST_CASE("Crash: a hit rocks it on its stand, more at the edge, and the sound swells and fades as it leans") {
    for (const SynthPatch& patch : {makeThinCrash(), makeMediumCrash()}) {
        INFO(patch.name);
        auto lean = [&](float position, float pressure, double seconds) {
            Player player(patch);
            player.params.controls.position = position;
            player.params.controls.pressure = pressure;
            Signal s;
            player.render(s, 480);
            player.program->strike(1.0f);
            return furthestLean(player, seconds);
        };
        const float edge = lean(1.0f, 0.0f, 1.0f), bell = lean(0.0f, 0.0f, 1.0f), held = lean(1.0f, 1.0f, 1.0f);
        Player player(patch);
        player.params.controls.position = 1.0f;
        player.program->strike(1.0f);
        const float first = furthestLean(player, 1.0f);
        furthestLean(player, 2.0f);
        const float later = furthestLean(player, 1.0f); // 3-4 s after
        MESSAGE(patch.name, ": leans ", edge * 30.0f, " degrees hit at the edge, ", bell * 30.0f, " at the bell, ", held * 30.0f,
                " held; 3-4 s later ", later * 30.0f);
        CHECK(edge * 30.0f > 4.0f);
        CHECK(edge * 30.0f < 25.0f);
        CHECK(bell < 0.2f * edge);
        CHECK(held < 0.1f * edge);
        CHECK(later > 0.1f * first); // it rocks for a long while
        CHECK(later < 0.8f * first);

        // The same hit with and without the swell: the difference comes and goes.
        SynthPatch still = patch;
        still.set(still.findType(NodeType::Swing)->id, param::swing::Depth, 0.0f);
        Player a(patch), b(still);
        a.params.controls.position = b.params.controls.position = 0.9f;
        const Signal swelling = a.hit(1.0f, 2.0), plain = b.hit(1.0f, 2.0);
        double louder = 0.0, quieter = 0.0;
        for (double t = 0.05; t < 2.0; t += 0.05) {
            const double ratio = 20.0 * std::log10(rms(swelling, t, t + 0.05) / rms(plain, t, t + 0.05));
            louder = std::max(louder, ratio);
            quieter = std::min(quieter, ratio);
        }
        MESSAGE(patch.name, ": swells up to ", louder, " dB and fades to ", quieter, " dB");
        CHECK(louder > 2.0);
        CHECK(quieter < -2.0);
    }
}

TEST_CASE("Cymbal: its Sound and Tone outputs add up to the whole cymbal; the Tone is the low modes") {
    for (float cascade : {0.0f, 0.3f}) {
        INFO("cascade ", cascade);
        auto play = [&](bool sound, bool tone) {
            Plain plain(NodeType::Cymbal);
            plain.patch.set(plain.body, param::cymbal::Cascade, cascade);
            plain.patch.set(plain.body, param::cymbal::WashDecay, 30.0f);
            plain.patch.links.erase(std::remove_if(plain.patch.links.begin(), plain.patch.links.end(),
                                                   [&](const PatchLink& l) { return l.to == plain.output; }),
                                    plain.patch.links.end());
            if (sound)
                plain.link(plain.body, 0, plain.output);
            if (tone)
                plain.link(plain.body, 1, plain.output);
            Player player(plain.patch);
            player.params.controls.position = 0.8f;
            return player.hit(0.9f, 1.0);
        };
        const Signal whole = play(true, true), wash = play(true, false), tone = play(false, true);
        float most = 0.0f;
        for (std::size_t i = 0; i < whole.size(); ++i)
            most = std::max(most, std::abs(whole[i] - wash[i] - tone[i]));
        MESSAGE("cascade ", cascade, ": brightness of the tone ", brightness(tone), ", of the wash ", brightness(wash));
        CHECK(most < 1e-4f * peak(whole));
        CHECK(rms(tone, 0.0, 1.0) > 0.0);
        CHECK(brightness(tone) < 0.5 * brightness(wash)); // below 8 times the pitch (200 Hz) .. above
        CHECK(brightness(tone) < 1600.0);
    }
}

TEST_CASE("Hi-hat and crashes: the cymbal's tone has an Output of its own; turned off, the crash and sizzle stay") {
    for (const SynthPatch& patch : {makeHiHat(), makeThinCrash(), makeMediumCrash()}) {
        INFO(patch.name);
        std::uint16_t main = 0, tone = 0;
        for (const PatchNode& n : patch.nodes)
            if (n.type == NodeType::Output)
                (std::any_of(patch.links.begin(), patch.links.end(),
                             [&](const PatchLink& l) { return l.to == n.id && l.fromOutput == 1 && patch.findNode(l.from)->type == NodeType::Cymbal; })
                     ? tone : main) = n.id;
        REQUIRE(main != 0);
        REQUIRE(tone != 0);
        CHECK(patch.get(tone, param::output::Level) == doctest::Approx(patch.get(main, param::output::Level) - 6.0f));
        auto hit = [&](float toneLevel, float washLevel) {
            SynthPatch p = patch;
            p.set(tone, param::output::Level, toneLevel);
            p.set(main, param::output::Level, washLevel);
            Player player(p);
            player.params.controls.position = 0.9f;
            player.params.controls.pedalLift = 1.0f; // the hi-hat open
            return player.hit(0.8f, 2.5);
        };
        const float level = patch.get(main, param::output::Level), toneLevel = patch.get(tone, param::output::Level);
        const Signal both = hit(toneLevel, level), washOnly = hit(-60.0f, level), toneOnly = hit(toneLevel, -60.0f);
        MESSAGE(patch.name, ": rms of the tone / the rest, 0-0.5 s ", rms(toneOnly, 0.0, 0.5) / rms(washOnly, 0.0, 0.5), ", 1-1.5 s ",
                rms(toneOnly, 1.0, 1.5) / rms(washOnly, 1.0, 1.5), ", 2-2.5 s ", rms(toneOnly, 2.0, 2.5) / rms(washOnly, 2.0, 2.5));
        CHECK(rms(washOnly, 0.0, 0.5) > 0.8 * rms(both, 0.0, 0.5)); // the crash is nearly all of it
        CHECK(rms(toneOnly, 0.0, 0.5) > 0.0);
        CHECK(brightness(toneOnly) < 0.5 * brightness(washOnly));
    }
}

TEST_CASE("Any settings stay stable") {
    std::mt19937 random(1);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (double rate : {44100.0, 48000.0, 96000.0})
        for (int round = 0; round < 60; ++round) {
            const bool alone = round % 3 == 0; // without a tube, which can go on collecting sound
            const SynthPatch presets[] = {makeHandDrum(), makeMarimba(), makeTablaDayan(), makeTablaBayan(), makeSnare(), makeRockKick(), makeJazzKick(), makeHiHat(),
                                  makeTambourine(), makeTambourineDouble(), makeTambourineHeadless(), makeTambourineHeadlessDouble(), makeThinCrash(), makeMediumCrash()};
            SynthPatch patch = alone ? Plain(std::array{NodeType::Head, NodeType::Bar, NodeType::Cymbal}[static_cast<std::size_t>(round / 3 % 3)]).patch
                                     : presets[static_cast<std::size_t>(round) % std::size(presets)];
            for (PatchNode& n : patch.nodes)
                if (n.type != NodeType::Output)
                    for (float& v : n.params)
                        v = unit(random) < 0.3f ? std::round(unit(random)) : unit(random); // extremes too
            INFO(patch.name, " at ", rate, " Hz, round ", round);
            std::string settings; // shown if it fails
            for (const PatchNode& n : patch.nodes) {
                settings += std::string("\n") + nodeInfo(n.type).name + ":";
                for (std::size_t i = 0; i < nodeInfo(n.type).params.size(); ++i)
                    settings += " " + std::string(nodeInfo(n.type).params[i].name) + "=" + std::to_string(patch.get(n.id, static_cast<int>(i)));
            }
            INFO(settings);
            Player player(patch, rate);
            Signal out;
            for (int block = 0; block < 60; ++block) {
                player.params.controls = {unit(random), unit(random), unit(random), unit(random), unit(random),
                                          2.0f * unit(random) - 1.0f, unit(random) < 0.5f ? 0.0f : unit(random), 0.0f,
                                          unit(random) < 0.5f ? 0.0f : unit(random), unit(random)};
                player.program->wake();
                if (block < 20 && block % 3 == 0)
                    player.program->strike(1.0f);
                player.render(out, 1 + static_cast<int>(unit(random) * 400.0f));
            }
            // A slow hi-hat pedal may still be closing (20 mm at 0.05 m/s takes 0.4 s): the clap when
            // it arrives is a sound of its own, not one growing.
            player.render(out, static_cast<int>(0.5 * rate));
            // Loudness in 50 ms windows. It can still rise a little after the strikes, without the
            // sound growing: modes that are nearly in tune with each other (Overtones just under 1)
            // beat slowly, and come into step later on.
            const auto window = static_cast<std::size_t>(0.05 * rate);
            auto loudest = [window](const Signal& x) {
                double most = 0.0;
                for (std::size_t i = 0; i + window <= x.size(); i += window / 2) {
                    double sum = 0.0;
                    for (std::size_t j = i; j < i + window; ++j)
                        sum += static_cast<double>(x[j]) * x[j];
                    most = std::max(most, std::sqrt(sum / static_cast<double>(window)));
                }
                return most;
            };
            const double before = loudest(out);
            Signal rest;
            player.render(rest, static_cast<int>(rate));
            out.insert(out.end(), rest.begin(), rest.end());
            REQUIRE(std::all_of(out.begin(), out.end(), [](float x) { return std::isfinite(x); }));
            CHECK(loudest(rest) <= (alone ? 1.25 : 5.0) * before); // nothing grows once the strikes stop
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
    for (const SynthPatch& patch : {makeHandDrum(), makeMarimba(), makeTablaDayan(), makeTablaBayan(), makeSnare(), makeRockKick(), makeJazzKick(), makeHiHat(),
                                  makeTambourine(), makeTambourineDouble(), makeTambourineHeadless(), makeTambourineHeadlessDouble(), makeThinCrash(), makeMediumCrash()})
        for (float position : {0.1f, 0.3f, 0.5f}) {
            Player player(patch);
            player.params.controls.position = position;
            player.params.controls.pedalLift = 1.0f; // the hi-hat open (closed it is quieter, as a real one)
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


TEST_CASE("Every node's settings fit in the room kept for them") {
    for (int t = 0; t < static_cast<int>(NodeType::Count); ++t)
        CHECK(nodeInfo(static_cast<NodeType>(t)).params.size() <= static_cast<std::size_t>(kMaxNodeParams));
}

TEST_CASE("Links: a circle is allowed only through a Control link, which is read a block late") {
    SynthPatch patch;
    const auto a = patch.addNode(NodeType::Lfo), b = patch.addNode(NodeType::Lfo);
    const auto filter = patch.addNode(NodeType::Filter), drive = patch.addNode(NodeType::Drive);
    std::string error;
    CHECK(patch.connect({a, 0, b, param::lfo::Rate}, error));
    CHECK(patch.connect({b, 0, a, param::lfo::Rate}, error)); // each moves the other
    CHECK(patch.connect({a, 0, a, param::lfo::Rate}, error)); // and itself
    CHECK(patch.connect({filter, 0, drive}, error));
    CHECK_FALSE(patch.connect({drive, 0, filter}, error)); // sound can't go round
    CHECK_FALSE(error.empty());
    REQUIRE(compilePatch(patch, error) != nullptr);

    // The hi-hat's: the bottom cymbal touches the top one, whose sound goes through the Swing, whose
    // Drop moves the bottom cymbal's Tilt.
    const SynthPatch hiHat = makeHiHat();
    const auto stop = hiHat.findType(NodeType::Stop)->id, swing = hiHat.findType(NodeType::Swing)->id;
    auto linked = [&](std::uint16_t from, int output, std::uint16_t to, int param) {
        return std::any_of(hiHat.links.begin(), hiHat.links.end(), [&](const PatchLink& l) {
            return l.from == from && l.fromOutput == output && l.to == to && l.toParam == param;
        });
    };
    CHECK(linked(stop, 2, swing, param::swing::Gap));
    CHECK(linked(swing, 2, stop, param::stop::Tilt));
    REQUIRE(compilePatch(hiHat, error) != nullptr);
}

namespace {
// The hi-hat hit with the foot lifted `lift`, the bottom cymbal's Cup and the top one's Clash as
// given. `heard`: 0 everything, 1 only the cymbal's Tone, 2 all but the Tone.
Signal hiHatHit(float lift, float cup, bool clash, double seconds, float position, int heard = 0) {
    SynthPatch patch = makeHiHat();
    patch.set(patch.findType(NodeType::Stop)->id, param::stop::Cup, cup);
    patch.set(patch.findType(NodeType::Swing)->id, param::swing::Clash, clash ? 1.0f : 0.0f);
    if (heard != 0)
        for (const PatchNode& n : patch.nodes)
            if (n.type == NodeType::Output) {
                const bool tone = std::any_of(patch.links.begin(), patch.links.end(),
                                              [&](const PatchLink& l) { return l.to == n.id && l.fromOutput == 1; });
                if (tone != (heard == 1))
                    patch.set(n.id, param::output::Level, -60.0f);
            }
    Player player(patch);
    player.params.controls.position = position;
    player.params.controls.pedalLift = lift;
    return player.hit(0.8f, seconds);
}
} // namespace

TEST_CASE("Hi-hat: the air cupped between the cymbals, as they close, makes it darker, shorter and boxier") {
    // Nearly closed, the cymbal rocking freely, with and without the Cup.
    const float pedal = 0.82f; // 0.65 mm apart
    const Signal plain = hiHatHit(pedal, 0.0f, false, 0.5, 0.7f), cupped = hiHatHit(pedal, 1.0f, false, 0.5, 0.7f);
    MESSAGE("nearly closed: brightness ", brightness(plain), " -> cupped ", brightness(cupped));
    CHECK(brightness(cupped) < 0.9 * brightness(plain));
    // The air film damps the low, round modes: the tone dies sooner.
    const Signal tone = hiHatHit(pedal, 0.0f, false, 0.5, 0.7f, 1), cuppedTone = hiHatHit(pedal, 1.0f, false, 0.5, 0.7f, 1);
    MESSAGE("the tone, 0.2-0.4 s: ", rms(tone, 0.2, 0.4), " -> cupped ", rms(cuppedTone, 0.2, 0.4));
    CHECK(rms(cuppedTone, 0.2, 0.4) < 0.5 * rms(tone, 0.2, 0.4));
    // The air between them rings: its two pitches (1.35 and 2.8 x 420 Hz) lose less than their
    // neighbours.
    const Signal rest = hiHatHit(pedal, 0.0f, false, 0.2, 0.7f, 2), cuppedRest = hiHatHit(pedal, 1.0f, false, 0.2, 0.7f, 2);
    auto change = [&](double hz) { return 20.0 * std::log10(levelAt(cuppedRest, hz, 0.0, 0.1) / levelAt(rest, hz, 0.0, 0.1)); };
    MESSAGE("cupped, dB: 567 Hz ", change(567.0), ", 800 Hz ", change(800.0), ", 1176 Hz ", change(1176.0), ", 1600 Hz ",
            change(1600.0));
    CHECK(change(567.0) > change(800.0) + 0.5);
    CHECK(change(1176.0) > change(1600.0) + 0.5);

    // Wide open there is hardly any air between them to cup.
    const Signal open = hiHatHit(1.0f, 0.0f, false, 0.5, 0.7f), openCupped = hiHatHit(1.0f, 1.0f, false, 0.5, 0.7f);
    const double louder = 20.0 * std::log10(rms(openCupped, 0.0, 0.5) / rms(open, 0.0, 0.5));
    MESSAGE("open: ", louder, " dB, brightness ", brightness(open), " -> ", brightness(openCupped));
    CHECK(std::abs(louder) < 1.0);
    CHECK(brightness(openCupped) > 0.95 * brightness(open));
    const Signal openTail = hiHatHit(1.0f, 0.0f, false, 1.5, 0.7f, 2), openCuppedTail = hiHatHit(1.0f, 1.0f, false, 1.5, 0.7f, 2);
    CHECK(rms(openCuppedTail, 1.0, 1.5) > 0.9 * rms(openTail, 1.0, 1.5)); // nor does it ring shorter
}

TEST_CASE("Hi-hat: a hit rocks the top cymbal, held when closed; half open its rim clashes on the bottom one") {
    auto lean = [](float lift, float position, bool clash = true) {
        SynthPatch patch = makeHiHat();
        patch.set(patch.findType(NodeType::Swing)->id, param::swing::Clash, clash ? 1.0f : 0.0f);
        Player player(patch);
        player.params.controls.position = position;
        player.params.controls.pedalLift = lift;
        Signal s;
        player.render(s, 480);
        player.program->strike(1.0f);
        return furthestLean(player, 1.0) * param::swing::kShownTilt;
    };
    const float edge = lean(1.0f, 1.0f, false), bell = lean(1.0f, 0.1f, false), closed = lean(0.0f, 1.0f, false);
    const float halfOpen = lean(0.82f, 1.0f), halfOpenFree = lean(0.82f, 1.0f, false);
    MESSAGE("top cymbal leans ", edge, " degrees hit at the edge, ", bell, " near the bell, ", closed, " closed; half open ",
            halfOpen, " (rocking freely ", halfOpenFree, ")");
    // Held between the clutch's felts: under a degree, much less than a crash.
    CHECK(edge > 0.3f);
    CHECK(edge < 1.0f);
    CHECK(bell < 0.5f * edge);
    CHECK(closed < 0.01f); // held
    // The preset rocks freely: its rim never comes down on the bottom cymbal.
    const SynthPatch preset = makeHiHat();
    CHECK(preset.get(preset.findType(NodeType::Swing)->id, param::swing::Clash) == 0.0f);
    // With Clash on, half open its rim can't dip further than the gap (0.65 mm at 17.8 cm: 0.21
    // degrees).
    CHECK(halfOpen < 0.25f);
    CHECK(halfOpenFree > 1.5f * halfOpen);
    // And it is soon still: the felts stop it.
    {
        Player player(makeHiHat());
        player.params.controls.position = 1.0f;
        player.params.controls.pedalLift = 1.0f;
        Signal s;
        player.render(s, 480);
        player.program->strike(1.0f);
        furthestLean(player, 1.0);
        CHECK(furthestLean(player, 0.2) * param::swing::kShownTilt < 0.01f * edge);
    }

    // Coming down on the bottom cymbal, its rim clashes: heard over the first rocks.
    const Signal clashing = hiHatHit(0.82f, 0.5f, true, 0.3, 1.0f), free = hiHatHit(0.82f, 0.5f, false, 0.3, 1.0f);
    MESSAGE("half open, 0-0.2 s: clashing ", rms(clashing, 0.0, 0.2), ", rocking freely ", rms(free, 0.0, 0.2));
    CHECK(rms(clashing, 0.0, 0.2) > 1.1 * rms(free, 0.0, 0.2));
}
