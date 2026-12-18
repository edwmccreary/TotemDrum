#include "totem/engine/Engine.h"
#include "totem/engine/SampleLoader.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace totem;

namespace {

// At 120 BPM and 48 kHz: one tick = 250 frames, one beat = 24000 frames, one bar = 96000 frames.
constexpr int kBlock = 480;

struct Rig {
    Engine engine;
    std::vector<float> l = std::vector<float>(kBlock), r = std::vector<float>(kBlock);
    std::vector<EngineEvent> events;
    float peak = 0.0f; // loudest sample since the last clearPeak()

    Rig() {
        engine.prepare(48000.0);
        send(cmd::setTempo(120.0));
    }
    void send(const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); }
    void send(CommandType t) { send(cmd::make(t)); }
    void render(int blocks = 1) {
        for (int b = 0; b < blocks; ++b) {
            engine.process(l.data(), r.data(), kBlock);
            for (float v : l)
                peak = std::max(peak, std::abs(v));
            EngineEvent e;
            while (engine.popEvent(e))
                events.push_back(e);
        }
    }
    int count(EventType type) const {
        return static_cast<int>(std::count_if(events.begin(), events.end(), [type](const EngineEvent& e) { return e.type == type; }));
    }
    TransportState state() const { return engine.transportState(); }
};

} // namespace

TEST_CASE("Play without recording starts the playhead immediately from the beginning") {
    Rig rig;
    rig.send(CommandType::Play);
    rig.render();
    CHECK(rig.state() == TransportState::Playing);
    CHECK(rig.count(EventType::CountInBeat) == 0);

    rig.render(98); // just under 1 s in total: beats at 0 s and 0.5 s
    CHECK(rig.count(EventType::Beat) == 2);

    // Play again while playing: back to the start.
    rig.send(CommandType::Play);
    rig.render();
    CHECK(rig.engine.songTick() == 2); // ticks at frames 0 and 250 of this block
}

TEST_CASE("Play with recording armed counts in one bar, then plays from the start") {
    Rig rig;
    rig.send(CommandType::ToggleRecording);
    rig.send(CommandType::Play);
    rig.render();
    CHECK(rig.state() == TransportState::CountIn);
    CHECK(rig.engine.isRecording());
    CHECK(rig.peak > 0.1f); // metronome click

    rig.render(198); // 95520 frames: still counting in
    CHECK(rig.state() == TransportState::CountIn);
    CHECK(rig.count(EventType::CountInBeat) == 4);
    CHECK(rig.engine.songTick() == 0);

    rig.render(2); // the bar ends at frame 96000
    CHECK(rig.state() == TransportState::Playing);
    CHECK(rig.engine.isRecording());
    CHECK(rig.engine.songTick() > 0);
    CHECK(rig.count(EventType::Beat) == 1);
}

TEST_CASE("Pause keeps the position and resume continues from it") {
    Rig rig;
    rig.send(CommandType::Play);
    rig.render(10);
    const std::int64_t paused = rig.engine.songTick();
    CHECK(paused > 0);

    rig.send(CommandType::TogglePause);
    rig.render(10);
    CHECK(rig.state() == TransportState::Stopped);
    CHECK(rig.engine.songTick() == paused);

    rig.send(CommandType::TogglePause);
    rig.render();
    CHECK(rig.state() == TransportState::Playing);
    CHECK(rig.engine.songTick() > paused);
    CHECK(rig.engine.songTick() < paused + 5);
}

TEST_CASE("Recording: punch-in while playing, ends on pause, counts in on resume") {
    Rig rig;
    rig.send(CommandType::Play);
    rig.render(10);

    rig.send(CommandType::ToggleRecording); // punch in: no count-in
    rig.render();
    CHECK(rig.state() == TransportState::Playing);
    CHECK(rig.engine.isRecording());

    rig.send(CommandType::TogglePause); // pausing ends recording
    rig.render();
    CHECK(rig.state() == TransportState::Stopped);
    CHECK_FALSE(rig.engine.isRecording());
    const std::int64_t paused = rig.engine.songTick();

    rig.send(CommandType::ToggleRecording); // arm while paused
    rig.send(CommandType::TogglePause);     // resume: count-in first, then continue from `paused`
    rig.render();
    CHECK(rig.state() == TransportState::CountIn);
    CHECK(rig.engine.songTick() == paused);
    rig.render(200);
    CHECK(rig.state() == TransportState::Playing);
    CHECK(rig.engine.isRecording());
    CHECK(rig.engine.songTick() > paused);
}

TEST_CASE("Play while recording stops recording and restarts without a count-in") {
    Rig rig;
    rig.send(CommandType::ToggleRecording);
    rig.send(CommandType::Play);
    rig.render(201);
    REQUIRE(rig.state() == TransportState::Playing);
    REQUIRE(rig.engine.isRecording());

    rig.send(CommandType::Play);
    rig.render();
    CHECK(rig.state() == TransportState::Playing);
    CHECK_FALSE(rig.engine.isRecording());
    CHECK(rig.engine.songTick() == 2);
}

TEST_CASE("Pause during count-in stops and disarms") {
    Rig rig;
    rig.send(CommandType::ToggleRecording);
    rig.send(CommandType::Play);
    rig.render(5);
    rig.send(CommandType::TogglePause);
    rig.render();
    CHECK(rig.state() == TransportState::Stopped);
    CHECK_FALSE(rig.engine.isRecording());
    CHECK(rig.engine.songTick() == 0);
}

TEST_CASE("Stopping leaves sounds ringing; StopAllSounds fades them out quickly") {
    Rig rig;
    auto sample = makeSample("long", 48000, 1, 48000);
    std::fill(sample->data.begin(), sample->data.end(), 0.5f);
    rig.send(cmd::assignSample(0, sample.get()));
    rig.send(CommandType::Play);
    rig.send(cmd::noteOn(0, 1.0f));
    rig.render();
    rig.send(CommandType::TogglePause);
    rig.render();
    CHECK(rig.engine.activeVoiceCount() == 1);

    rig.send(CommandType::StopAllSounds); // 5 ms fade = 240 frames, within one block
    rig.render();
    CHECK(rig.engine.activeVoiceCount() == 0);
}

TEST_CASE("Metronome clicks in normal playback only when enabled") {
    Rig quiet;
    quiet.send(CommandType::Play);
    quiet.render(60);
    CHECK(quiet.peak == 0.0f);

    Rig clicking;
    Command on = cmd::make(CommandType::SetMetronome);
    on.value = 1.0f;
    clicking.send(on);
    clicking.send(CommandType::Play);
    clicking.render(60);
    CHECK(clicking.peak > 0.1f);
}
