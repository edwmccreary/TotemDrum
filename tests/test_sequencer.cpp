#include "totem/engine/CompiledSong.h"
#include "totem/engine/Sequencer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <vector>

using namespace totem;

namespace {

struct Out final : SequencerOutput {
    struct Ev {
        char type; // '+' note on, '-' note off, 'v' value
        int instrument, lane;
        float pitch, value;
        double pos;
    };
    const Sequencer* seq = nullptr;
    std::vector<Ev> events;

    void sequencerNoteOn(int i, int l, float p, float v) noexcept override { events.push_back({'+', i, l, p, v, seq->songPosition()}); }
    void sequencerNoteOff(int i, int l, float p) noexcept override { events.push_back({'-', i, l, p, 0.0f, seq->songPosition()}); }
    void sequencerValue(int i, int l, ChannelKind, int, float v) noexcept override { events.push_back({'v', i, l, 0.0f, v, seq->songPosition()}); }

    std::vector<Ev> of(char type) const {
        std::vector<Ev> r;
        std::copy_if(events.begin(), events.end(), std::back_inserter(r), [type](const Ev& e) { return e.type == type; });
        return r;
    }
};

struct Rig {
    Sequencer seq;
    Out out;
    std::unique_ptr<CompiledSong> live;
    std::vector<std::unique_ptr<CompiledSong>> retired;

    Rig() {
        out.seq = &seq;
        seq.setOutput(&out);
    }
    void set(const Song& song) {
        auto c = compileSong(song, live.get());
        seq.setSong(c.get());
        retired.push_back(std::move(live));
        live = std::move(c);
    }
    void play() {
        seq.rewind();
        seq.start(0.0);
    }
    // Advances exactly as the engine does: straight to each next event.
    void runTo(double target) {
        for (int guard = 0; guard < 100000 && seq.songPosition() < target; ++guard)
            seq.advanceTo(std::min(target, seq.songPosition() + std::max(1e-9, seq.ticksUntilNextEvent())));
    }
};

Sequence& addSequence(Song& song, std::int64_t length, std::int64_t loopStart = 0, std::int64_t loopEnd = -1) {
    song.sequences.reserve(8); // tests keep references to earlier sequences
    Sequence& s = song.addSequence("test");
    s.length = length;
    s.loopStart = loopStart;
    s.loopEnd = loopEnd < 0 ? length : loopEnd;
    s.tracks.push_back(Track{song.newId(), 0, kAllLanes, {}});
    return s;
}

Channel& addChannel(Song& song, Sequence& seq, int lane, ChannelKind kind, std::vector<Point> points) {
    Channel& c = seq.tracks[0].channels.emplace_back();
    c.id = song.newId();
    c.lane = lane;
    c.kind = kind;
    c.points = std::move(points);
    return c;
}

// A note on `lane` from `start` to `end` (gate + velocity).
void addNote(Song& song, Sequence& seq, int lane, std::int64_t start, std::int64_t end, float velocity = 1.0f) {
    Channel* gate = seq.tracks[0].find(lane, ChannelKind::Gate);
    if (gate == nullptr)
        gate = &addChannel(song, seq, lane, ChannelKind::Gate, {});
    gate->set(start, 1.0f);
    gate->set(end, 0.0f);
    Channel* vel = seq.tracks[0].find(lane, ChannelKind::Velocity);
    if (vel == nullptr)
        vel = &addChannel(song, seq, lane, ChannelKind::Velocity, {});
    vel->set(start, velocity);
    vel->set(end, 0.0f);
}

} // namespace

TEST_CASE("Sequencer: notes start and end at their points, with their velocity") {
    Song song;
    Sequence& s = addSequence(song, 384);
    addNote(song, s, 2, 0, 48, 0.5f);
    addNote(song, s, 2, 96, 144, 0.9f);

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(200.0);

    const auto ons = rig.out.of('+');
    const auto offs = rig.out.of('-');
    REQUIRE(ons.size() == 2);
    REQUIRE(offs.size() == 2);
    CHECK(ons[0].pos == doctest::Approx(0.0));
    CHECK(ons[0].lane == 2);
    CHECK(ons[0].value == doctest::Approx(0.5f));
    CHECK(ons[0].pitch == doctest::Approx(kDefaultPitch));
    CHECK(offs[0].pos == doctest::Approx(48.0));
    CHECK(ons[1].pos == doctest::Approx(96.0));
    CHECK(ons[1].value == doctest::Approx(0.9f));
    CHECK(offs[1].pos == doctest::Approx(144.0));
}

TEST_CASE("Sequencer: plays to the end once, then loops the loop region") {
    Song song;
    Sequence& s = addSequence(song, 384, 192, 384);
    addNote(song, s, 0, 0, 10);   // only in the first pass
    addNote(song, s, 1, 192, 202); // every loop

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(384.0 + 192.0 * 2 + 1.0);

    std::vector<double> lane0, lane1;
    for (const auto& e : rig.out.of('+'))
        (e.lane == 0 ? lane0 : lane1).push_back(e.pos);
    CHECK(lane0 == std::vector<double>{0.0});
    REQUIRE(lane1.size() == 4);
    CHECK(lane1[0] == doctest::Approx(192.0));
    CHECK(lane1[1] == doctest::Approx(384.0));
    CHECK(lane1[2] == doctest::Approx(576.0));
    CHECK(lane1[3] == doctest::Approx(768.0));
}

TEST_CASE("Sequencer: a note held at the loop end is released there") {
    Song song;
    Sequence& s = addSequence(song, 96);
    Channel& gate = addChannel(song, s, 0, ChannelKind::Gate, {{48, 1.0f}}); // never turned off
    (void)gate;

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(150.0);
    const auto ons = rig.out.of('+');
    const auto offs = rig.out.of('-');
    REQUIRE(ons.size() == 2);
    REQUIRE(offs.size() == 1);
    CHECK(ons[0].pos == doctest::Approx(48.0));
    CHECK(offs[0].pos == doctest::Approx(96.0));
    CHECK(ons[1].pos == doctest::Approx(144.0));
}

TEST_CASE("Sequencer: backwards, notes start where they originally ended") {
    Song song;
    Sequence& s = addSequence(song, 384);
    s.direction = PlayDirection::Reverse;
    addNote(song, s, 0, 50, 150, 0.7f);

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(383.0);

    const auto ons = rig.out.of('+');
    const auto offs = rig.out.of('-');
    REQUIRE(ons.size() == 1);
    REQUIRE(offs.size() == 1);
    CHECK(ons[0].pos == doctest::Approx(384.0 - 150.0));
    CHECK(ons[0].value == doctest::Approx(0.7f));
    CHECK(offs[0].pos == doctest::Approx(384.0 - 50.0));
}

TEST_CASE("Sequencer: backwards, back-to-back notes each retrigger") {
    Song song;
    Sequence& s = addSequence(song, 384);
    s.direction = PlayDirection::Reverse;
    addChannel(song, s, 0, ChannelKind::Gate, {{0, 1.0f}, {96, 1.0f}, {192, 0.0f}});
    addChannel(song, s, 0, ChannelKind::Velocity, {{0, 0.25f}, {96, 0.75f}, {192, 0.0f}});

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(383.0);

    const auto ons = rig.out.of('+');
    REQUIRE(ons.size() == 2);
    CHECK(ons[0].pos == doctest::Approx(384.0 - 192.0));
    CHECK(ons[0].value == doctest::Approx(0.75f)); // the later note comes first
    CHECK(ons[1].pos == doctest::Approx(384.0 - 96.0));
    CHECK(ons[1].value == doctest::Approx(0.25f));
}

TEST_CASE("Sequencer: speed scales time against the song") {
    for (double speed : {2.0, 0.5, 1.5}) {
        Song song;
        Sequence& s = addSequence(song, 384);
        s.speed = speed;
        addNote(song, s, 0, 96, 100);

        Rig rig;
        rig.set(song);
        rig.play();
        rig.runTo(300.0);
        const auto ons = rig.out.of('+');
        REQUIRE(!ons.empty());
        CHECK(ons[0].pos == doctest::Approx(96.0 / speed));
    }
}

TEST_CASE("Sequencer: values from several sequences are averaged, ignoring zeros") {
    Song song;
    Sequence& a = addSequence(song, 384);
    Sequence& b = addSequence(song, 384);
    Sequence& c = addSequence(song, 384);
    addChannel(song, a, 0, ChannelKind::Pressure, {{0, 0.4f}, {100, 0.0f}});
    addChannel(song, b, 0, ChannelKind::Pressure, {{0, 0.8f}});
    addChannel(song, c, 0, ChannelKind::Pressure, {{0, 0.0f}, {200, 0.2f}});

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(300.0);

    const auto values = rig.out.of('v');
    REQUIRE(values.size() == 3);
    CHECK(values[0].pos == doctest::Approx(0.0));
    CHECK(values[0].value == doctest::Approx(0.6f)); // (0.4 + 0.8) / 2; c's 0 does not count
    CHECK(values[1].pos == doctest::Approx(100.0));
    CHECK(values[1].value == doctest::Approx(0.8f)); // a dropped to 0
    CHECK(values[2].pos == doctest::Approx(200.0));
    CHECK(values[2].value == doctest::Approx(0.5f)); // (0.8 + 0.2) / 2
}

TEST_CASE("Sequencer: gates from several sequences merge; different pitches are separate notes") {
    SUBCASE("same pitch, same instant: one note, held until both release") {
        Song song;
        Sequence& a = addSequence(song, 384);
        Sequence& b = addSequence(song, 384);
        addNote(song, a, 0, 0, 50, 0.4f);
        addNote(song, b, 0, 0, 80, 0.8f);
        Rig rig;
        rig.set(song);
        rig.play();
        rig.runTo(100.0);
        const auto ons = rig.out.of('+');
        const auto offs = rig.out.of('-');
        REQUIRE(ons.size() == 1);
        CHECK(ons[0].value == doctest::Approx(0.6f)); // velocities averaged
        REQUIRE(offs.size() == 1);
        CHECK(offs[0].pos == doctest::Approx(80.0));
    }
    SUBCASE("different pitches: chord") {
        Song song;
        Sequence& a = addSequence(song, 384);
        Sequence& b = addSequence(song, 384);
        addNote(song, a, 0, 0, 50);
        addNote(song, b, 0, 0, 50);
        addChannel(song, a, 0, ChannelKind::Pitch, {{0, 60.0f}});
        addChannel(song, b, 0, ChannelKind::Pitch, {{0, 67.0f}});
        Rig rig;
        rig.set(song);
        rig.play();
        rig.runTo(100.0);
        const auto ons = rig.out.of('+');
        REQUIRE(ons.size() == 2);
        CHECK(ons[0].pitch != ons[1].pitch);
        CHECK(rig.out.of('-').size() == 2);
    }
}

TEST_CASE("Sequencer: inactive sequences are silent and do not count in averages") {
    Song song;
    Sequence& a = addSequence(song, 384);
    Sequence& b = addSequence(song, 384);
    addNote(song, a, 0, 0, 50);
    addChannel(song, a, 1, ChannelKind::Pressure, {{0, 0.4f}});
    addChannel(song, b, 1, ChannelKind::Pressure, {{0, 0.8f}});
    a.active = false;

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(100.0);
    CHECK(rig.out.of('+').empty());
    const auto values = rig.out.of('v');
    REQUIRE(values.size() == 1);
    CHECK(values[0].value == doctest::Approx(0.8f));
}

TEST_CASE("Sequencer: stop releases notes; resuming does not restart them mid-note") {
    Song song;
    Sequence& s = addSequence(song, 384);
    addNote(song, s, 0, 0, 100);
    addNote(song, s, 0, 200, 250);

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(50.0);
    rig.seq.stop();
    CHECK(rig.out.of('-').size() == 1);
    rig.seq.start(60.0);
    rig.runTo(300.0);
    const auto ons = rig.out.of('+');
    REQUIRE(ons.size() == 2);
    CHECK(ons[1].pos == doctest::Approx(200.0));
}

TEST_CASE("Sequencer: editing while playing keeps time and held notes") {
    Song song;
    Sequence& s = addSequence(song, 384);
    addNote(song, s, 0, 0, 100);

    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(50.0);

    // Add a note behind the playhead and one ahead of it.
    addNote(song, song.sequences[0], 1, 10, 20);
    addNote(song, song.sequences[0], 2, 150, 160);
    rig.set(song);
    rig.runTo(200.0);

    const auto ons = rig.out.of('+');
    REQUIRE(ons.size() == 2); // lane 0 at 0 and lane 2 at 150; lane 1 is behind the playhead
    CHECK(ons[1].lane == 2);
    CHECK(ons[1].pos == doctest::Approx(150.0));
    const auto offs = rig.out.of('-');
    REQUIRE(offs.size() == 2);
    CHECK(offs[0].lane == 0); // the note held across the edit still ends on time
    CHECK(offs[0].pos == doctest::Approx(100.0));

    // Removing the sequence releases what it holds.
    rig.runTo(390.0); // lane 0 is held again from 384
    song.sequences.clear();
    rig.set(song);
    CHECK(rig.out.events.back().type == '-');
    CHECK(rig.out.events.back().lane == 0);
}

TEST_CASE("Sequencer: record position is just behind the playhead") {
    Song song;
    Sequence& s = addSequence(song, 384);
    song.recordSequenceId = s.id;
    Rig rig;
    rig.set(song);
    rig.play();
    rig.runTo(100.6);
    Sequencer::RecordPosition where;
    REQUIRE(rig.seq.recordPosition(where));
    CHECK(where.tick == 100);
    CHECK_FALSE(where.reverse);

    song.sequences[0].direction = PlayDirection::Reverse;
    rig.set(song);
    REQUIRE(rig.seq.recordPosition(where));
    CHECK(where.reverse);
    CHECK(where.tick == 283); // position 283.4 playing down: the tick below it
}
