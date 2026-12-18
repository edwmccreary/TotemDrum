#include "totem/app/TakeRecorder.h"
#include "totem/engine/CompiledSong.h"
#include "totem/engine/Engine.h"
#include "totem/engine/SampleLoader.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace totem;

namespace {

// At 120 BPM and 48 kHz one song tick is 250 frames and one bar is 96000 frames.
constexpr int kBlock = 480;

struct Rig {
    Engine engine;
    std::shared_ptr<Sample> sample = makeSample("const", 48000, 1, 48000);
    std::vector<float> l = std::vector<float>(kBlock), r = std::vector<float>(kBlock);
    std::vector<EngineEvent> events;
    std::int64_t frame = 0;
    std::int64_t firstSound = -1; // frame of the first non-silent output
    std::unique_ptr<CompiledSong> song;

    Rig() {
        std::fill(sample->data.begin(), sample->data.end(), 1.0f);
        engine.prepare(48000.0);
        send(cmd::setTempo(120.0));
        send(cmd::assignSample(0, sample.get()));
    }
    void send(const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); }
    void setSong(const Song& s) {
        auto next = compileSong(s, song.get());
        send(cmd::setSong(next.get()));
        render(); // the engine has taken it; the old one may go
        song = std::move(next);
    }
    void render(int blocks = 1) {
        for (int b = 0; b < blocks; ++b) {
            engine.process(l.data(), r.data(), kBlock);
            for (int i = 0; i < kBlock && firstSound < 0; ++i)
                if (l[static_cast<std::size_t>(i)] != 0.0f)
                    firstSound = frame + i;
            frame += kBlock;
            EngineEvent e;
            while (engine.popEvent(e))
                events.push_back(e);
        }
    }
    std::vector<EngineEvent> of(EventType type) const {
        std::vector<EngineEvent> out;
        std::copy_if(events.begin(), events.end(), std::back_inserter(out), [type](const EngineEvent& e) { return e.type == type; });
        return out;
    }
};

Song oneNoteSong(std::int64_t tick, double speed) {
    Song song = Song::makeDefault();
    Sequence& s = song.sequences[0];
    s.speed = speed;
    song.laneTrack(s, 0, 0).find(ChannelKind::Gate)->points = {{tick, 1.0f}, {tick + 4, 0.0f}};
    return song;
}

} // namespace

TEST_CASE("Engine: sequenced notes are sample-accurate at any speed") {
    struct Case {
        std::int64_t tick;
        double speed;
        std::int64_t frame;
    };
    for (const Case& c : {Case{96, 1.0, 24000}, Case{96, 1.5, 16000}, Case{1, 1.5, 167}, Case{3, 0.5, 1500}}) {
        CAPTURE(c.tick);
        CAPTURE(c.speed);
        Rig rig;
        rig.setSong(oneNoteSong(c.tick, c.speed));
        const std::int64_t start = rig.frame;
        rig.send(cmd::make(CommandType::Play));
        rig.render(60);
        REQUIRE(rig.firstSound >= 0);
        CHECK(rig.firstSound - start == c.frame);
        CHECK(rig.of(EventType::PadTriggered).size() == 1);
    }
}

TEST_CASE("Engine: live playing while recording is reported at the sequence position") {
    Rig rig;
    rig.setSong(Song::makeDefault());
    rig.send(cmd::make(CommandType::ToggleRecording));
    rig.send(cmd::make(CommandType::Play));
    rig.render(200); // one bar of count-in
    rig.render(50);  // then 24000 frames of playing: beat 2, tick 96
    CHECK(rig.engine.transportState() == TransportState::Playing);
    rig.send(cmd::noteOn(0, 0.8f));
    rig.render(10); // 4800 frames = 19.2 ticks
    rig.send(cmd::padPressure(0, 0.3f));
    rig.send(cmd::noteOff(0));
    rig.render();

    const auto on = rig.of(EventType::RecordNoteOn);
    const auto off = rig.of(EventType::RecordNoteOff);
    const auto pressure = rig.of(EventType::RecordPressure);
    REQUIRE(on.size() == 1);
    REQUIRE(off.size() == 1);
    REQUIRE(pressure.size() == 1);
    CHECK(on[0].position == 96);
    CHECK(on[0].value == doctest::Approx(0.8f));
    CHECK(on[0].id == rig.song->sequences[0].id);
    CHECK(off[0].position == 115);
    CHECK(pressure[0].position == 115);
}

TEST_CASE("Engine: a note held when the playhead stops is ended there; nothing is recorded when not recording") {
    Rig rig;
    rig.setSong(Song::makeDefault());
    rig.send(cmd::make(CommandType::Play));
    rig.render(10);
    rig.send(cmd::noteOn(1, 1.0f));
    rig.render();
    CHECK(rig.of(EventType::RecordNoteOn).empty());

    rig.send(cmd::make(CommandType::ToggleRecording)); // punch in
    rig.send(cmd::noteOn(2, 1.0f));
    rig.render(5);
    rig.send(cmd::make(CommandType::TogglePause));
    rig.render();
    CHECK(rig.of(EventType::RecordNoteOn).size() == 1);
    REQUIRE(rig.of(EventType::RecordNoteOff).size() == 1);
    CHECK(rig.of(EventType::RecordNoteOff)[0].pad == 2);
}

// --- TakeRecorder -------------------------------------------------------------------------------

namespace {

EngineEvent rec(EventType type, int pad, std::int64_t tick, float value = 1.0f, bool reverse = false, std::uint32_t id = 1) {
    EngineEvent e;
    e.type = type;
    e.pad = static_cast<std::uint8_t>(pad);
    e.position = tick;
    e.value = value;
    e.reverse = reverse;
    e.id = id;
    return e;
}

const Channel& channelOf(const Song& song, int pad, ChannelKind kind) {
    const Track* t = song.sequences[0].findTrack(0, pad);
    REQUIRE(t != nullptr);
    const Channel* c = t->find(kind);
    REQUIRE(c != nullptr);
    return *c;
}

std::vector<std::pair<std::int64_t, float>> pointsOf(const Channel& c) {
    std::vector<std::pair<std::int64_t, float>> out;
    for (const auto& p : c.points)
        out.emplace_back(p.tick, p.value);
    return out;
}

using Pts = std::vector<std::pair<std::int64_t, float>>;

} // namespace

TEST_CASE("TakeRecorder: a forward note becomes gate, velocity and pressure points") {
    Song song = Song::makeDefault();
    app::TakeRecorder recorder;
    CHECK(recorder.apply(song, rec(EventType::RecordNoteOn, 3, 96, 0.8f)));
    CHECK(recorder.apply(song, rec(EventType::RecordPressure, 3, 100, 0.5f)));
    CHECK_FALSE(recorder.apply(song, rec(EventType::RecordPressure, 3, 101, 0.501f))); // too small a change
    CHECK(recorder.apply(song, rec(EventType::RecordNoteOff, 3, 120)));

    CHECK(pointsOf(channelOf(song, 3, ChannelKind::Gate)) == Pts{{96, 1.0f}, {120, 0.0f}});
    CHECK(pointsOf(channelOf(song, 3, ChannelKind::Velocity)) == Pts{{96, 0.8f}, {120, 0.0f}});
    CHECK(pointsOf(channelOf(song, 3, ChannelKind::Pressure)) == Pts{{100, 0.5f}, {120, 0.0f}});
}

TEST_CASE("TakeRecorder: overdubbing replaces note starts inside the new note") {
    Song song = Song::makeDefault();
    app::TakeRecorder recorder;
    recorder.apply(song, rec(EventType::RecordNoteOn, 0, 100));
    recorder.apply(song, rec(EventType::RecordNoteOff, 0, 110));
    recorder.apply(song, rec(EventType::RecordNoteOn, 0, 200));
    recorder.apply(song, rec(EventType::RecordNoteOff, 0, 210));

    recorder.apply(song, rec(EventType::RecordNoteOn, 0, 90, 0.5f));
    recorder.apply(song, rec(EventType::RecordNoteOff, 0, 150));
    CHECK(pointsOf(channelOf(song, 0, ChannelKind::Gate)) == Pts{{90, 1.0f}, {150, 0.0f}, {200, 1.0f}, {210, 0.0f}});
}

TEST_CASE("TakeRecorder: a note ending where the next one starts keeps that start") {
    Song song = Song::makeDefault();
    app::TakeRecorder recorder;
    recorder.apply(song, rec(EventType::RecordNoteOn, 0, 100));
    recorder.apply(song, rec(EventType::RecordNoteOff, 0, 110));
    recorder.apply(song, rec(EventType::RecordNoteOn, 0, 50));
    recorder.apply(song, rec(EventType::RecordNoteOff, 0, 100));
    CHECK(pointsOf(channelOf(song, 0, ChannelKind::Gate)) == Pts{{50, 1.0f}, {100, 1.0f}, {110, 0.0f}});
}

TEST_CASE("TakeRecorder: a note held across the loop runs to the end") {
    Song song = Song::makeDefault(); // length 1536
    app::TakeRecorder recorder;
    recorder.apply(song, rec(EventType::RecordNoteOn, 0, 1500));
    recorder.apply(song, rec(EventType::RecordNoteOff, 0, 20));
    CHECK(pointsOf(channelOf(song, 0, ChannelKind::Gate)) == Pts{{1500, 1.0f}});
}

TEST_CASE("TakeRecorder: playing backwards, the note is written to play back the same way") {
    Song song = Song::makeDefault();
    app::TakeRecorder recorder;
    // Struck at tick 300 while moving down, released at tick 250.
    CHECK_FALSE(recorder.apply(song, rec(EventType::RecordNoteOn, 0, 300, 0.6f, true)));
    CHECK(recorder.apply(song, rec(EventType::RecordNoteOff, 0, 250, 0.0f, true)));
    CHECK(pointsOf(channelOf(song, 0, ChannelKind::Gate)) == Pts{{250, 1.0f}, {301, 0.0f}});
    CHECK(pointsOf(channelOf(song, 0, ChannelKind::Velocity)) == Pts{{250, 0.6f}, {301, 0.0f}});
}

TEST_CASE("Recorded take plays back from the sequencer") {
    Rig rig;
    Song song = Song::makeDefault();
    app::TakeRecorder recorder;
    recorder.apply(song, rec(EventType::RecordNoteOn, 0, 96, 1.0f, false, song.sequences[0].id));
    recorder.apply(song, rec(EventType::RecordNoteOff, 0, 100, 0.0f, false, song.sequences[0].id));
    rig.setSong(song);
    const std::int64_t start = rig.frame;
    rig.send(cmd::make(CommandType::Play));
    rig.render(60);
    CHECK(rig.firstSound - start == 24000);
}

TEST_CASE("TakeRecorder: each pad gets its own track with gate, pitch, velocity and pressure") {
    Song song = Song::makeDefault();
    app::TakeRecorder recorder;
    recorder.apply(song, rec(EventType::RecordNoteOn, 2, 0));
    recorder.apply(song, rec(EventType::RecordNoteOff, 2, 10));
    recorder.apply(song, rec(EventType::RecordNoteOn, 5, 20));
    recorder.apply(song, rec(EventType::RecordNoteOff, 5, 30));

    const Sequence& seq = song.sequences[0];
    REQUIRE(seq.tracks.size() == 2);
    for (int pad : {2, 5}) {
        const Track* t = seq.findTrack(0, pad);
        REQUIRE(t != nullptr);
        CHECK(t->channels.size() == 4);
        for (ChannelKind kind : {ChannelKind::Gate, ChannelKind::Pitch, ChannelKind::Velocity, ChannelKind::Pressure})
            CHECK(t->find(kind) != nullptr);
        CHECK(t->find(ChannelKind::Pitch)->points.empty()); // plays the original pitch
    }
}

TEST_CASE("Engine: a pad track's pitch channel transposes its notes") {
    // A sample that is silent except at frames 0 and 2: an octave up (2x speed) reaches frame 2
    // one output frame after the note starts instead of two.
    Rig rig;
    std::fill(rig.sample->data.begin(), rig.sample->data.end(), 0.0f);
    rig.sample->data[0] = 0.5f;
    rig.sample->data[2] = 1.0f;

    Song song = Song::makeDefault();
    Track& t = song.laneTrack(song.sequences[0], 0, 0);
    t.find(ChannelKind::Gate)->points = {{0, 1.0f}, {4, 0.0f}};
    t.find(ChannelKind::Pitch)->points = {{0, 72.0f}};
    rig.setSong(song);
    const std::int64_t start = rig.frame;
    rig.send(cmd::make(CommandType::Play));
    rig.render();
    CHECK(rig.firstSound == start);
    CHECK(std::abs(rig.l[1]) == doctest::Approx(0.70710678f)); // frame 2 of the sample, centre pan
}
