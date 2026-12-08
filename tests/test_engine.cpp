#include "totem/engine/Engine.h"
#include "totem/engine/SampleLoader.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

using namespace totem;

namespace {
constexpr float kCentreGain = 0.70710678f; // equal-power pan at centre

std::shared_ptr<Sample> constantSample(std::int64_t frames, float value = 1.0f) {
    auto s = makeSample("const", 48000, 1, frames);
    std::fill(s->data.begin(), s->data.end(), value);
    return s;
}

struct Output {
    std::vector<float> l, r;
    explicit Output(int n) : l(static_cast<std::size_t>(n)), r(static_cast<std::size_t>(n)) {}
    void render(Engine& e) { e.process(l.data(), r.data(), static_cast<int>(l.size())); }
};

void push(Engine& e, const Command& c) { REQUIRE(e.pushCommand(CommandSource::Control, c)); }
} // namespace

TEST_CASE("Note-on plays the pad's sample until it ends") {
    Engine engine;
    engine.prepare(48000.0);
    auto sample = constantSample(100);
    push(engine, cmd::assignSample(0, sample.get()));
    push(engine, cmd::noteOn(0, 1.0f));

    Output out(64);
    out.render(engine);
    CHECK(out.l[0] == doctest::Approx(kCentreGain));
    CHECK(out.r[63] == doctest::Approx(kCentreGain));

    out.render(engine); // frames 64..127: sample ends after frame 99
    CHECK(out.l[35] == doctest::Approx(kCentreGain));
    CHECK(out.l[36] == 0.0f);
    CHECK(engine.activeVoiceCount() == 0);

    EngineEvent event;
    REQUIRE(engine.popEvent(event));
    CHECK(event.type == EventType::PadTriggered);
    CHECK(event.pad == 0);
}

TEST_CASE("Velocity scales level") {
    Engine engine;
    engine.prepare(48000.0);
    auto sample = constantSample(1000);
    push(engine, cmd::assignSample(0, sample.get()));
    push(engine, cmd::noteOn(0, 0.5f));
    Output out(16);
    out.render(engine);
    CHECK(out.l[0] == doctest::Approx(0.5f * kCentreGain));
}

TEST_CASE("Pad with no sample is silent") {
    Engine engine;
    engine.prepare(48000.0);
    push(engine, cmd::noteOn(3, 1.0f));
    Output out(32);
    out.render(engine);
    CHECK(std::all_of(out.l.begin(), out.l.end(), [](float v) { return v == 0.0f; }));
}

TEST_CASE("Choke group: triggering one pad stops the other") {
    Engine engine;
    engine.prepare(48000.0);
    auto sample = constantSample(48000);
    for (int pad : {0, 1}) {
        push(engine, cmd::assignSample(pad, sample.get()));
        push(engine, cmd::setPadParam(pad, PadParam::ChokeGroup, 1));
        push(engine, cmd::setPadParam(pad, PadParam::Release, 0));
    }
    Output out(16);
    push(engine, cmd::noteOn(0, 1.0f));
    out.render(engine);
    CHECK(engine.activeVoiceCount() == 1);
    push(engine, cmd::noteOn(1, 1.0f));
    out.render(engine);
    CHECK(engine.activeVoiceCount() == 1);
}

TEST_CASE("Gate mode releases on note-off; one-shot ignores it") {
    Engine engine;
    engine.prepare(48000.0);
    auto sample = constantSample(48000);
    push(engine, cmd::assignSample(0, sample.get()));
    push(engine, cmd::setPadParam(0, PadParam::Release, 0));
    Output out(16);

    push(engine, cmd::noteOn(0, 1.0f));
    out.render(engine);
    push(engine, cmd::noteOff(0));
    out.render(engine);
    CHECK(engine.activeVoiceCount() == 1); // one-shot keeps playing

    push(engine, cmd::make(CommandType::AllNotesOff));
    push(engine, cmd::setPadParam(0, PadParam::PlayMode, 1));
    push(engine, cmd::noteOn(0, 1.0f));
    out.render(engine);
    push(engine, cmd::noteOff(0));
    out.render(engine);
    CHECK(engine.activeVoiceCount() == 0);
}

TEST_CASE("Pressure modulates level when PressureToGain is set") {
    Engine engine;
    engine.prepare(48000.0);
    auto sample = constantSample(48000);
    push(engine, cmd::assignSample(0, sample.get()));
    push(engine, cmd::setPadParam(0, PadParam::PressureToGain, 1));
    push(engine, cmd::setPadParam(0, PadParam::VelocitySensitivity, 0));
    push(engine, cmd::noteOn(0, 1.0f));
    push(engine, cmd::padPressure(0, 0.25f));

    Output out(4800); // 100 ms: smoothing (5 ms) has settled
    out.render(engine);
    CHECK(out.l.back() == doctest::Approx(0.25f * kCentreGain).epsilon(0.01));
}

TEST_CASE("Reassigning a pad stops voices using the old sample") {
    Engine engine;
    engine.prepare(48000.0);
    auto a = constantSample(48000);
    auto b = constantSample(48000);
    push(engine, cmd::assignSample(0, a.get()));
    push(engine, cmd::noteOn(0, 1.0f));
    Output out(16);
    out.render(engine);
    CHECK(engine.activeVoiceCount() == 1);
    push(engine, cmd::assignSample(0, b.get()));
    out.render(engine);
    CHECK(engine.activeVoiceCount() == 0);
}

TEST_CASE("Voice stealing keeps polyphony bounded") {
    Engine engine;
    engine.prepare(48000.0);
    auto sample = constantSample(48000);
    push(engine, cmd::assignSample(0, sample.get()));
    for (int i = 0; i < kMaxVoices + 10; ++i)
        push(engine, cmd::noteOn(0, 1.0f));
    Output out(16);
    out.render(engine);
    CHECK(engine.activeVoiceCount() == kMaxVoices);
}

TEST_CASE("Transport emits a beat event every kInternalPpqn ticks") {
    Engine engine;
    engine.prepare(48000.0);
    push(engine, cmd::setTempo(120.0));
    push(engine, cmd::make(CommandType::TransportStart));
    Output out(480);
    for (int i = 0; i < 99; ++i) // just under one second: beats at 0 s and 0.5 s
        out.render(engine);

    int beats = 0;
    EngineEvent e;
    while (engine.popEvent(e))
        beats += e.type == EventType::Beat ? 1 : 0;
    CHECK(beats == 2);
}
