#include "totem/engine/Engine.h"
#include "totem/engine/SampleBank.h"
#include "totem/engine/SampleLoader.h"

#include <doctest/doctest.h>

#include <vector>

using namespace totem;

TEST_CASE("SampleBank frees a released sample only after the engine has moved on") {
    Engine engine;
    engine.prepare(48000.0);
    SampleBank bank(engine);

    std::weak_ptr<const Sample> weak;
    const Sample* raw = nullptr;
    {
        std::shared_ptr<const Sample> sample = makeSample("s", 48000, 1, 64);
        weak = sample;
        raw = bank.retain(sample);
    }
    CHECK(bank.liveCount() == 1);

    REQUIRE(engine.pushCommand(CommandSource::Control, cmd::assignSample(0, nullptr)));
    bank.release(raw);
    bank.collectGarbage();
    CHECK(bank.pendingCount() == 1);
    CHECK_FALSE(weak.expired());

    std::vector<float> l(32), r(32);
    engine.process(l.data(), r.data(), 32);
    bank.collectGarbage();
    CHECK_FALSE(weak.expired()); // one block is not enough

    engine.process(l.data(), r.data(), 32);
    bank.collectGarbage();
    CHECK(weak.expired());
    CHECK(bank.pendingCount() == 0);
}

TEST_CASE("SampleBank reference-counts a sample shared by several pads") {
    Engine engine;
    SampleBank bank(engine);
    auto sample = makeSample("s", 48000, 1, 64);
    const Sample* a = bank.retain(sample);
    const Sample* b = bank.retain(sample);
    CHECK(a == b);
    bank.release(a);
    CHECK(bank.liveCount() == 1);
    bank.release(b);
    CHECK(bank.liveCount() == 0);
    CHECK(bank.pendingCount() == 1);
}
