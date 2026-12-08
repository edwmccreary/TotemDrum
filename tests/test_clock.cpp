#include "totem/engine/Clock.h"
#include "totem/engine/Config.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

using namespace totem;

namespace {
// Drives the clock the same way Engine::process does and records the frame of every tick.
std::vector<std::int64_t> runClock(Clock& clock, int totalFrames, int blockSize) {
    std::vector<std::int64_t> tickFrames;
    std::int64_t frame = 0;
    for (int block = 0; block < totalFrames / blockSize; ++block) {
        int done = 0;
        while (done < blockSize) {
            const int chunk = std::min(blockSize - done, clock.framesUntilNextTick());
            done += chunk;
            std::int64_t tick = 0;
            if (clock.advance(chunk, tick))
                tickFrames.push_back(frame + done);
        }
        frame += blockSize;
    }
    return tickFrames;
}
} // namespace

TEST_CASE("Clock ticks at kInternalPpqn per beat, sample-accurately") {
    Clock clock;
    clock.prepare(48000.0);
    clock.setTempo(120.0); // 250 samples per tick at 96 PPQN
    clock.start();

    // A tick landing exactly on a block's end fires at that boundary (it belongs to the next
    // block's first frame), so count only ticks inside the first second.
    auto ticks = runClock(clock, 48000, 128);
    std::erase_if(ticks, [](std::int64_t f) { return f >= 48000; });
    CHECK(ticks.size() == 2 * kInternalPpqn); // 2 beats per second
    REQUIRE(ticks.size() > 2);
    CHECK(ticks[0] == 0);
    CHECK(ticks[1] == 250);
    CHECK(ticks[2] == 500);
}

TEST_CASE("Clock produces no ticks while stopped") {
    Clock clock;
    clock.prepare(48000.0);
    CHECK(runClock(clock, 4800, 64).empty());
}

TEST_CASE("Clock follows external MIDI clock tempo") {
    Clock clock;
    clock.prepare(48000.0);
    clock.setSource(ClockSource::MidiExternal);
    const std::int64_t intervalNs = 20'000'000; // 24 PPQN at 125 BPM
    for (int i = 0; i < 200; ++i)
        clock.onMidiClockTick(i * intervalNs);
    CHECK(clock.tempo() == doctest::Approx(125.0).epsilon(0.001));
}
