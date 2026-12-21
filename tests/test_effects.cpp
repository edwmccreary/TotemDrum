#include "totem/app/DrumMachine.h"
#include "totem/app/Presets.h"
#include "totem/engine/Effects.h"
#include "totem/engine/Engine.h"
#include "totem/engine/SampleLoader.h"
#include "totem/hal/SimControlSurface.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace totem;

namespace {

constexpr double kRate = 48000.0;

// Runs a chain over an impulse (1 at frame 0, in both channels) for `frames`, in blocks of 256.
struct Run {
    std::vector<float> l, r;
};
Run impulse(EffectChain& chain, EffectPlace place, int frames, EffectContext context = {}) {
    Run out{std::vector<float>(static_cast<std::size_t>(frames)), std::vector<float>(static_cast<std::size_t>(frames))};
    out.l[0] = out.r[0] = 1.0f;
    for (int done = 0; done < frames; done += 256) {
        const int n = std::min(256, frames - done);
        chain.process(place, out.l.data() + done, out.r.data() + done, n, context);
    }
    return out;
}

int loudest(const std::vector<float>& x, int from, int to) {
    int best = from;
    for (int i = from; i < to; ++i)
        if (std::abs(x[static_cast<std::size_t>(i)]) > std::abs(x[static_cast<std::size_t>(best)]))
            best = i;
    return best;
}

double energy(const std::vector<float>& x, int from, int to) {
    double e = 0.0;
    for (int i = from; i < to; ++i)
        e += static_cast<double>(x[static_cast<std::size_t>(i)]) * x[static_cast<std::size_t>(i)];
    return e;
}

PadEffects one(const EffectSettings& e) {
    PadEffects effects{};
    effects[0] = e;
    return effects;
}

EffectSettings delayOf(float ms, float feedback, float mix) {
    EffectSettings e = makeEffect(EffectType::Delay);
    e.params[delay::Sync] = 0.0f;
    e.params[delay::Time] = ms;
    e.params[delay::Feedback] = feedback;
    e.params[delay::Mix] = mix;
    e.params[delay::Tone] = 18000.0f;
    return e;
}

} // namespace

TEST_CASE("Delay: echoes at its time, each quieter by the feedback; the sound itself by the mix") {
    auto chain = makeEffectChain(one(delayOf(100.0f, 0.5f, 0.5f)), kRate);
    REQUIRE(chain);
    CHECK(chain->has(EffectPlace::AfterRoom));
    CHECK_FALSE(chain->has(EffectPlace::BeforeRoom));
    const Run out = impulse(*chain, EffectPlace::AfterRoom, 24000);
    CHECK(out.l[0] == doctest::Approx(1.0f)); // the sound itself, in full at mix 0.5
    const int first = loudest(out.l, 100, 7200);
    CHECK(std::abs(first - 4800) <= 2); // 100 ms
    const int second = loudest(out.l, 7200, 12000);
    CHECK(std::abs(second - 9600) <= 2);
    const float ratio = std::abs(out.l[static_cast<std::size_t>(second)]) / std::abs(out.l[static_cast<std::size_t>(first)]);
    CHECK(ratio == doctest::Approx(0.5f).epsilon(0.1));

    // Only the echoes at mix 1; nothing passes in the other place.
    auto wet = makeEffectChain(one(delayOf(100.0f, 0.0f, 1.0f)), kRate);
    const Run echoes = impulse(*wet, EffectPlace::AfterRoom, 9600);
    CHECK(echoes.l[0] == doctest::Approx(0.0f));
    CHECK(energy(echoes.l, 7000, 9600) < 1e-9); // no feedback: one echo
    const Run untouched = impulse(*wet, EffectPlace::BeforeRoom, 9600);
    CHECK(untouched.l[0] == 1.0f);
    CHECK(energy(untouched.l, 1, 9600) == 0.0);
}

TEST_CASE("Delay: synced to the tempo, and ping-pong") {
    EffectSettings e = delayOf(100.0f, 0.5f, 1.0f);
    e.params[delay::Sync] = 1.0f;
    e.params[delay::Note] = 8.0f; // 1/4
    REQUIRE(std::string(kDelayNotes[8].name) == "1/4");
    auto chain = makeEffectChain(one(e), kRate);
    const Run out = impulse(*chain, EffectPlace::AfterRoom, 40000, {kRate * 60.0 / 120.0}); // 120 BPM
    CHECK(std::abs(loudest(out.l, 1, 30000) - 24000) <= 2);
    auto faster = makeEffectChain(one(e), kRate);
    const Run quick = impulse(*faster, EffectPlace::AfterRoom, 40000, {kRate * 60.0 / 150.0}); // 150 BPM
    CHECK(std::abs(loudest(quick.l, 1, 30000) - 19200) <= 2);

    EffectSettings p = delayOf(50.0f, 0.8f, 1.0f);
    p.params[delay::PingPong] = 1.0f;
    auto pong = makeEffectChain(one(p), kRate);
    const Run pp = impulse(*pong, EffectPlace::AfterRoom, 6000);
    CHECK(energy(pp.l, 2000, 3600) > 0.1);   // the first echo on the left...
    CHECK(energy(pp.r, 2000, 3600) < 1e-9);  // ...not the right
    CHECK(energy(pp.r, 4400, 6000) > 0.05);  // the second on the right
    CHECK(energy(pp.l, 4400, 6000) < 1e-9);
}

TEST_CASE("Reverb: a tail that dies away by its decay, wide or mono") {
    auto make = [](float decay, float width) {
        EffectSettings e = makeEffect(EffectType::Reverb);
        e.params[reverb::Decay] = decay;
        e.params[reverb::Width] = width;
        e.params[reverb::Mix] = 1.0f;
        e.params[reverb::PreDelay] = 0.0f;
        return makeEffectChain(one(e), kRate);
    };
    auto shortTail = make(0.5f, 1.0f);
    const Run a = impulse(*shortTail, EffectPlace::AfterRoom, 96000);
    const double early = energy(a.l, 0, 12000), late = energy(a.l, 24000, 36000);
    CHECK(early > 1e-3);
    CHECK(late < early * 1e-3); // 0.5 s later: well over 30 dB down
    CHECK(energy(a.l, 0, 96000) != doctest::Approx(energy(a.r, 0, 96000)).epsilon(1e-6)); // left and right differ

    auto longTail = make(4.0f, 1.0f);
    const Run b = impulse(*longTail, EffectPlace::AfterRoom, 96000);
    CHECK(energy(b.l, 24000, 36000) > 100.0 * late);

    auto mono = make(1.5f, 0.0f);
    const Run m = impulse(*mono, EffectPlace::AfterRoom, 24000);
    for (std::size_t i = 0; i < m.l.size(); i += 97)
        CHECK(m.l[i] == doctest::Approx(m.r[i]).epsilon(1e-6));
    for (float x : b.l)
        REQUIRE(std::isfinite(x));
}

TEST_CASE("Effects: a slot that is off or empty does nothing; a silent effect rests once its sound is out") {
    PadEffects effects{};
    CHECK_FALSE(makeEffectChain(effects, kRate));
    effects[1] = delayOf(100.0f, 0.5f, 1.0f);
    effects[1].on = false;
    CHECK_FALSE(makeEffectChain(effects, kRate));

    auto chain = makeEffectChain(one(delayOf(20.0f, 0.3f, 0.5f)), kRate);
    impulse(*chain, EffectPlace::AfterRoom, 48000);
    // Long after: silence in, silence out, without running (it would also give silence).
    std::vector<float> l(256), r(256);
    float loudestLate = 0.0f;
    for (int block = 0; block < 2000; ++block) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        chain->process(EffectPlace::AfterRoom, l.data(), r.data(), 256, {});
        if (block > 1000)
            for (float x : l)
                loudestLate = std::max(loudestLate, std::abs(x));
    }
    CHECK(loudestLate == 0.0f);
    // And wakes for new sound.
    const Run again = impulse(*chain, EffectPlace::AfterRoom, 4800);
    CHECK(std::abs(loudest(again.l, 100, 4800) - 960) <= 2);
}

TEST_CASE("Engine: a pad's effects, before the room or after it, and on a dry pad") {
    auto click = makeSample("click", 48000, 1, 4);
    std::fill(click->data.begin(), click->data.end(), 1.0f);
    // Where the sound is after the first 100 ms: the delay's echo.
    auto heard = [&](bool inRoom, EffectPlace place) {
        Engine engine;
        engine.prepare(kRate);
        EffectSettings e = delayOf(100.0f, 0.0f, 0.5f);
        e.place = place;
        auto chain = makeEffectChain(one(e), kRate);
        REQUIRE(engine.pushCommand(CommandSource::Control, cmd::assignSample(0, click.get())));
        REQUIRE(engine.pushCommand(CommandSource::Control, cmd::setPadParam(0, PadParam::InRoom, inRoom ? 1.0f : 0.0f)));
        REQUIRE(engine.pushCommand(CommandSource::Control, cmd::setPadEffects(0, chain.get())));
        REQUIRE(engine.pushCommand(CommandSource::Control, cmd::noteOn(0, 1.0f)));
        std::vector<float> l(14400), r(14400);
        for (std::size_t done = 0; done < l.size(); done += 256)
            engine.process(l.data() + done, r.data() + done, static_cast<int>(std::min<std::size_t>(256, l.size() - done)));
        std::vector<float> sum(l.size());
        for (std::size_t i = 0; i < l.size(); ++i)
            sum[i] = l[i] + r[i];
        const double direct = energy(sum, 0, 4000);
        const double echo = energy(sum, 4700, 9000);
        return std::pair{direct, echo};
    };
    for (bool inRoom : {false, true})
        for (EffectPlace place : {EffectPlace::BeforeRoom, EffectPlace::AfterRoom}) {
            CAPTURE(inRoom);
            CAPTURE(static_cast<int>(place));
            const auto [direct, echo] = heard(inRoom, place);
            CHECK(direct > 0.0);
            CHECK(echo > 0.05 * direct); // the echo, 100 ms on
        }
}

TEST_CASE("Effects: kept in instrument presets; the drum machine changes settings without remaking them") {
    app::InstrumentPreset preset = app::factoryInstruments()[2];
    preset.effects[0] = delayOf(250.0f, 0.6f, 0.4f);
    preset.effects[0].place = EffectPlace::BeforeRoom;
    preset.effects[0].params[delay::Sync] = 1.0f;
    preset.effects[0].params[delay::Note] = 3.0f;
    preset.effects[1] = makeEffect(EffectType::Reverb);
    preset.effects[1].on = false;
    const std::string text = app::instrumentToJson(preset, {});
    CHECK(text.find("\"1/16 D\"") != std::string::npos); // a choice by its name
    app::InstrumentPreset back;
    std::string error;
    REQUIRE_MESSAGE(app::instrumentFromJson(text, {}, back, error), error);
    for (std::size_t s = 0; s < 2; ++s) {
        CHECK(back.effects[s].type == preset.effects[s].type);
        CHECK(back.effects[s].place == preset.effects[s].place);
        CHECK(back.effects[s].on == preset.effects[s].on);
        for (std::size_t p = 0; p < kMaxEffectParams; ++p)
            CHECK(back.effects[s].params[p] == doctest::Approx(preset.effects[s].params[p]));
    }
    CHECK(back.effects[2].type == EffectType::None);
    CHECK_FALSE(app::instrumentFromJson(
        R"({"kind": "TotemDrum instrument", "version": 1, "effects": [{"type": "Flanger"}]})", {}, back, error));
    CHECK(error.find("Flanger") != std::string::npos);

    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    REQUIRE(app::usePadInstrument(machine, 3, back, error));
    CHECK(machine.padEffects(3)[0].type == EffectType::Delay);
    machine.setPadEffectParam(3, 0, delay::Feedback, 5.0f); // kept to its range
    CHECK(machine.padEffects(3)[0].params[delay::Feedback] == doctest::Approx(0.95f));
    CHECK(app::padInstrument(machine, 3).effects[0].params[delay::Feedback] == doctest::Approx(0.95f));
}
