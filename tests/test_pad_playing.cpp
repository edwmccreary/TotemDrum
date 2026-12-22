// Note repeat, side-to-side release control, pad modes and the default kit.

#include "totem/app/AppOptions.h"
#include "totem/app/ControlIds.h"
#include "totem/app/DrumMachine.h"
#include "totem/app/NoteRepeat.h"
#include "totem/app/Scales.h"
#include "totem/app/TakeRecorder.h"
#include "totem/engine/CompiledSong.h"
#include "totem/engine/Engine.h"
#include "totem/engine/SampleLoader.h"
#include "totem/engine/synth/SynthProgram.h"
#include "totem/hal/SimControlSurface.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

using namespace totem;

namespace {

// 120 BPM at 48 kHz: one tick = 250 frames, 1/8 = 12000, 1/16 = 6000, 1/32 = 3000.
// One block is one tick, so block numbers are ticks.
constexpr int kBlock = 250;

struct Rig {
    Engine engine;
    std::shared_ptr<Sample> click = makeSample("click", 48000, 1, 1); // a single 1
    std::shared_ptr<Sample> longSound = makeSample("long", 48000, 1, 480000);
    std::vector<float> l = std::vector<float>(kBlock), r = std::vector<float>(kBlock);
    std::vector<std::int64_t> hits; // frames where something sounded
    std::vector<EngineEvent> events;
    std::int64_t frame = 0;
    std::unique_ptr<CompiledSong> song;

    Rig() {
        click->data[0] = 1.0f;
        std::fill(longSound->data.begin(), longSound->data.end(), 1.0f);
        engine.prepare(48000.0);
        send(cmd::setTempo(120.0));
        send(cmd::assignSample(0, click.get()));
        send(cmd::assignSample(1, click.get()));
        send(cmd::assignSample(2, longSound.get()));
    }
    void send(const Command& c) { REQUIRE(engine.pushCommand(CommandSource::Control, c)); }
    void render(int blocks = 1) {
        for (int b = 0; b < blocks; ++b) {
            engine.process(l.data(), r.data(), kBlock);
            for (int i = 0; i < kBlock; ++i)
                if (l[static_cast<std::size_t>(i)] != 0.0f)
                    hits.push_back(frame + i);
            frame += kBlock;
            EngineEvent e;
            while (engine.popEvent(e))
                events.push_back(e);
        }
    }
    void setSong(const Song& s) {
        auto next = compileSong(s, song.get());
        send(cmd::setSong(next.get()));
        render();
        song = std::move(next);
    }
    void hold(int pad, int repeatTicks) {
        send(cmd::noteOn(pad, 1.0f));
        send(cmd::padValue(CommandType::PadRepeat, pad, static_cast<float>(repeatTicks)));
    }
    float level() const { return l.back(); }
};

using Frames = std::vector<std::int64_t>;

} // namespace

TEST_CASE("Strip regions: 1/8 at the bottom, 1/16 in the middle, 1/32 at the top") {
    using namespace app;
    CHECK(repeatTicksAt(0.0f, 0) == 48);
    CHECK(repeatTicksAt(0.5f, 0) == 24);
    CHECK(repeatTicksAt(1.0f, 0) == 12);
    // A finger resting on a border stays in the region it came from.
    CHECK(repeatTicksAt(0.34f, kRepeatEighth) == kRepeatEighth);
    CHECK(repeatTicksAt(0.33f, kRepeatSixteenth) == kRepeatSixteenth);
    CHECK(repeatTicksAt(0.36f, kRepeatEighth) == kRepeatSixteenth);
    CHECK(repeatTicksAt(0.66f, kRepeatThirtySecond) == kRepeatThirtySecond);
    CHECK(repeatTicksAt(0.67f, kRepeatSixteenth) == kRepeatSixteenth);
    CHECK(repeatTicksAt(1.0f, kRepeatEighth) == kRepeatThirtySecond);
}

TEST_CASE("Repeat, stopped: the first pad sets the timing and a second one lines up") {
    Rig rig;
    rig.render(7);
    rig.hold(0, 24);
    const std::int64_t start = rig.frame;
    rig.render(50);
    CHECK(rig.hits == Frames{start, start + 6000, start + 12000});

    rig.hits.clear();
    rig.hold(1, 24); // struck at tick 50: at once, then on the first pad's grid
    rig.render(30);
    CHECK(rig.hits == Frames{start + 50 * 250, start + 72 * 250});

    rig.send(cmd::noteOff(0));
    rig.send(cmd::noteOff(1));
    rig.hits.clear();
    rig.render(100);
    CHECK(rig.hits.empty());
}

TEST_CASE("Repeat, playing: the strike is immediate and the repeats are on the beat") {
    Rig rig;
    rig.send(cmd::make(CommandType::Play));
    const std::int64_t start = rig.frame;
    rig.render(5);
    rig.hold(0, 12);
    rig.render(34); // up to tick 39
    CHECK(rig.hits == Frames{start + 5 * 250, start + 12 * 250, start + 24 * 250, start + 36 * 250});

    // The finger slides down to 1/8 notes.
    rig.hits.clear();
    rig.send(cmd::padValue(CommandType::PadRepeat, 0, 48.0f));
    rig.render(70);
    CHECK(rig.hits == Frames{start + 48 * 250, start + 96 * 250});

    // No finger on the strip: no repeats, although the pad is still held.
    rig.hits.clear();
    rig.send(cmd::padValue(CommandType::PadRepeat, 0, 0.0f));
    rig.render(100);
    CHECK(rig.hits.empty());
}

TEST_CASE("Repeat: a strike just before the beat doesn't sound twice") {
    Rig rig;
    rig.send(cmd::make(CommandType::Play));
    const std::int64_t start = rig.frame;
    rig.render(22);
    rig.hold(0, 24);
    rig.render(30);
    CHECK(rig.hits == Frames{start + 22 * 250, start + 48 * 250});
}

TEST_CASE("Repeats are recorded exactly on the grid and play back once") {
    Rig rig;
    Song song = Song::makeDefault();
    rig.setSong(song);
    rig.send(cmd::make(CommandType::Play));
    rig.send(cmd::make(CommandType::ToggleRecording));
    rig.render(10);
    rig.hold(0, 24);
    rig.render(50);
    rig.send(cmd::noteOff(0));
    rig.render();

    app::TakeRecorder recorder;
    for (const EngineEvent& e : rig.events)
        recorder.apply(song, e);
    const Track* track = song.sequences[0].findTrack(0, 0);
    REQUIRE(track != nullptr);
    std::vector<std::pair<std::int64_t, float>> gate;
    for (const Point& p : track->find(ChannelKind::Gate)->points)
        gate.emplace_back(p.tick, p.value);
    CHECK(gate == std::vector<std::pair<std::int64_t, float>>{{10, 1.0f}, {24, 1.0f}, {48, 1.0f}, {60, 0.0f}});
    CHECK(track->channels.size() == 4); // the release time wasn't changed, so it has no channel

    rig.send(cmd::make(CommandType::ToggleRecording));
    rig.setSong(song);
    rig.send(cmd::make(CommandType::Play));
    rig.hits.clear();
    const std::int64_t start = rig.frame;
    rig.render(100);
    CHECK(std::count(rig.hits.begin(), rig.hits.end(), start + 24 * 250) == 1);
    CHECK(std::count(rig.hits.begin(), rig.hits.end(), start + 48 * 250) == 1);
}

TEST_CASE("Side to side: right rings out, left dampens") {
    auto levelAfter = [](float value, int ticksHeld, int ticksReleased) {
        Rig rig;
        rig.send(cmd::padControl(2, kReleaseTimeControl, value));
        rig.send(cmd::noteOn(2, 1.0f));
        rig.render(ticksHeld);
        if (ticksReleased > 0) {
            rig.send(cmd::noteOff(2));
            rig.send(cmd::padControl(2, kReleaseTimeControl, 0.5f)); // the spring
            rig.render(ticksReleased);
        }
        return rig.level() / 0.70710678f;
    };
    // Held: only damping changes anything.
    CHECK(levelAfter(0.5f, 100, 0) == doctest::Approx(1.0));
    CHECK(levelAfter(1.0f, 100, 0) == doctest::Approx(1.0));
    CHECK(levelAfter(0.0f, 10, 0) == 0.0f);
    // Let go: the pad's own 600 ms release is 115.2 ticks.
    CHECK(levelAfter(0.5f, 1, 57) == doctest::Approx(0.505).epsilon(0.02));
    CHECK(levelAfter(0.75f, 1, 57) == doctest::Approx(0.753).epsilon(0.02)); // twice as long
    CHECK(levelAfter(1.0f, 1, 500) == doctest::Approx(1.0));
    CHECK(levelAfter(0.5f, 1, 130) == 0.0f);
}

TEST_CASE("Side to side: moving left dampens notes that are already ringing") {
    Rig rig;
    rig.send(cmd::padControl(2, kReleaseTimeControl, 1.0f));
    rig.send(cmd::noteOn(2, 1.0f));
    rig.render();
    rig.send(cmd::noteOff(2));
    rig.render(50);
    CHECK(rig.engine.activeVoiceCount() == 1);
    rig.send(cmd::padControl(2, kReleaseTimeControl, 0.0f));
    rig.render(10);
    CHECK(rig.engine.activeVoiceCount() == 0);
}

TEST_CASE("The release time is recorded and played back") {
    Rig rig;
    Song song = Song::makeDefault();
    rig.setSong(song);
    rig.send(cmd::make(CommandType::Play));
    rig.send(cmd::make(CommandType::ToggleRecording));
    rig.render(10);
    rig.send(cmd::padControl(2, kReleaseTimeControl, 1.0f)); // ring out
    rig.send(cmd::noteOn(2, 1.0f));
    rig.render(10);
    rig.send(cmd::noteOff(2));
    rig.send(cmd::padControl(2, kReleaseTimeControl, 0.5f));
    rig.render();
    app::TakeRecorder recorder;
    for (const EngineEvent& e : rig.events)
        recorder.apply(song, e);

    rig.send(cmd::make(CommandType::AllNotesOff));
    rig.setSong(song);
    rig.send(cmd::make(CommandType::Play));
    rig.render(300); // long after the pad's own release would have ended
    CHECK(rig.level() == doctest::Approx(0.70710678f));
}

TEST_CASE("Free play: the pad ignores the sequencer") {
    Rig rig;
    Song song = Song::makeDefault();
    for (int pad : {0, 1})
        song.laneTrack(song.sequences[0], 0, pad).find(ChannelKind::Gate)->points = {{20, 1.0f}, {24, 0.0f}};
    rig.setSong(song);
    rig.send(cmd::padValue(CommandType::PadFreePlay, 0, 1.0f));
    rig.send(cmd::make(CommandType::Play));
    rig.render(10);
    rig.send(cmd::noteOn(0, 1.0f)); // sounds
    rig.render(20);

    std::vector<int> played;
    int recorded = 0;
    for (const EngineEvent& e : rig.events) {
        if (e.type == EventType::PadTriggered)
            played.push_back(e.pad);
        recorded += e.type == EventType::RecordNoteOn;
    }
    CHECK(played == std::vector<int>{0, 1}); // pad 1 by hand, then pad 2 by the sequencer
    CHECK(recorded == 0);
}

TEST_CASE("Free play: played while recording, the pad is recorded afresh and follows the sequencer again") {
    Rig rig;
    Song song = Song::makeDefault();
    for (int pad : {0, 1})
        song.laneTrack(song.sequences[0], 0, pad).find(ChannelKind::Gate)->points = {{2000, 1.0f}, {2010, 0.0f}};
    rig.setSong(song);
    rig.send(cmd::padValue(CommandType::PadFreePlay, 0, 1.0f));
    rig.send(cmd::make(CommandType::Play));
    rig.send(cmd::make(CommandType::ToggleRecording));
    rig.render(10);
    rig.send(cmd::noteOn(0, 0.8f));
    rig.render(5);
    rig.send(cmd::noteOff(0));
    rig.render(5);

    std::vector<EventType> types;
    app::TakeRecorder recorder;
    for (const EngineEvent& e : rig.events) {
        const bool padEvent = e.type == EventType::PadTriggered || e.type == EventType::RecordClearPad ||
                              e.type == EventType::PadFreePlayChanged || e.type == EventType::RecordNoteOn ||
                              e.type == EventType::RecordNoteOff;
        if (e.pad == 0 && padEvent)
            types.push_back(e.type);
        recorder.apply(song, e);
    }
    CHECK(types == std::vector<EventType>{EventType::PadTriggered, EventType::RecordClearPad,
                                          EventType::PadFreePlayChanged, EventType::RecordNoteOn,
                                          EventType::RecordNoteOff});

    // Pad 1 holds only the new note; pad 2 is untouched.
    const Sequence& seq = song.sequences[0];
    const auto& gate = seq.findTrack(0, 0)->find(ChannelKind::Gate)->points;
    REQUIRE(gate.size() == 2);
    CHECK(gate[0].value == 1.0f);
    CHECK(gate[0].tick < 2000);
    CHECK(seq.findTrack(0, 1)->find(ChannelKind::Gate)->points.size() == 2);

    // Played again, it is recorded like any other pad: no more clearing.
    rig.events.clear();
    rig.send(cmd::noteOn(0, 0.8f));
    rig.render(5);
    CHECK(std::none_of(rig.events.begin(), rig.events.end(),
                       [](const EngineEvent& e) { return e.type == EventType::RecordClearPad; }));
}

TEST_CASE("Notes played with a pitch of their own keep it when recorded") {
    Rig rig;
    Song song = Song::makeDefault();
    song.laneTrack(song.sequences[0], 0, 3).find(ChannelKind::Gate)->points = {{3000, 1.0f}, {3010, 0.0f}};
    rig.setSong(song);
    rig.send(cmd::make(CommandType::Play));
    rig.send(cmd::make(CommandType::ToggleRecording));
    rig.render(10);
    rig.send(cmd::noteOn(3, 0.8f, 67.0f)); // pad control: a fifth up
    rig.render(5);
    rig.send(cmd::noteOff(3));
    rig.render(5);
    rig.send(cmd::noteOn(3, 0.8f)); // its own pitch
    rig.render(5);
    rig.send(cmd::noteOff(3));
    rig.render(5);

    app::TakeRecorder recorder;
    for (const EngineEvent& e : rig.events)
        recorder.apply(song, e);
    const Track& track = *song.sequences[0].findTrack(0, 3);
    const auto& gate = track.find(ChannelKind::Gate)->points;
    const Channel& pitch = *track.find(ChannelKind::Pitch);
    std::vector<float> pitches;
    for (const Point& p : gate)
        if (p.value > 0.0f)
            pitches.push_back(pitch.valueAt(p.tick));
    // The note that was already there keeps its own pitch too.
    CHECK(pitches == std::vector<float>{67.0f, kDefaultPitch, kDefaultPitch});
}

TEST_CASE("Free play: switching over releases the note the sequencer is holding") {
    Rig rig;
    Song song = Song::makeDefault();
    song.laneTrack(song.sequences[0], 0, 2).find(ChannelKind::Gate)->points = {{0, 1.0f}, {1000, 0.0f}};
    rig.setSong(song);
    rig.send(cmd::make(CommandType::Play));
    rig.render(10);
    CHECK(rig.engine.activeVoiceCount() == 1);
    rig.send(cmd::padValue(CommandType::PadFreePlay, 2, 1.0f));
    rig.render(130);
    CHECK(rig.engine.activeVoiceCount() == 0);
}

TEST_CASE("Drum machine: pad buttons toggle the mode, and the newest finger sets the repeat") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    const auto& pad = machine.touchPad(3);
    const auto button = static_cast<std::uint16_t>(app::ids::kButtonPadBase + 3);
    auto click = [&] {
        surface.inject({hal::ControlType::Button, button, 1.0f});
        surface.inject({hal::ControlType::Button, button, 0.0f});
        machine.update();
    };
    CHECK(pad.mode == app::PadMode::Sequencer);
    click();
    CHECK(pad.mode == app::PadMode::FreePlay);
    CHECK(machine.touchPad(2).mode == app::PadMode::Sequencer);
    click();
    CHECK(pad.mode == app::PadMode::Sequencer);

    auto press = [&](std::uint16_t id, bool down) {
        surface.inject({hal::ControlType::Button, id, down ? 1.0f : 0.0f});
        machine.update();
    };
    auto touch = [&](std::initializer_list<float> positions) {
        hal::StripFrame f;
        for (float p : positions)
            f.touches[f.count++] = {p, 0.3f};
        surface.setStrip(3, f);
        machine.update();
        return pad.repeatTicks;
    };
    CHECK(touch({0.1f}) == 0); // note repeat is off until F1 is pressed
    press(app::ids::kButtonRepeat, true);
    press(app::ids::kButtonRepeat, false);
    CHECK(machine.noteRepeat());
    CHECK(pad.repeatTicks == app::kRepeatEighth);
    CHECK(touch({0.1f, 0.9f}) == app::kRepeatThirtySecond);
    CHECK(touch({0.1f}) == app::kRepeatEighth);
    CHECK(touch({}) == 0);
    touch({0.5f});
    press(app::ids::kButtonRepeat, true);
    CHECK(pad.repeatTicks == 0);
}

TEST_CASE("Drum machine: the striking finger, resting fingers and F3 + strip for pitch") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    const auto& pad = machine.touchPad(1);
    auto strip = [&](std::initializer_list<float> positions) {
        hal::StripFrame f;
        for (float p : positions)
            f.touches[f.count++] = {p, 0.3f};
        surface.setStrip(1, f);
        machine.update();
    };
    auto strike = [&] {
        surface.inject({hal::ControlType::PadStrike, 1, 1.0f});
        machine.update();
    };
    auto wait = [&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        machine.update();
    };
    strip({0.2f}); // a finger that lands without a strike rests there
    CHECK(pad.handAmount == 0.0f);
    wait();
    CHECK(pad.handAmount > 0.3f);
    CHECK(pad.handPosition == doctest::Approx(0.2));

    strip({0.2f, 0.8f}); // a second one strikes: touch first, then the impact
    strike();
    CHECK(pad.strikePosition == doctest::Approx(0.8));
    CHECK(pad.handPosition == doctest::Approx(0.2));
    wait();
    CHECK(pad.handPosition == doctest::Approx(0.2)); // it doesn't turn into a resting one

    strip({});
    surface.inject({hal::ControlType::PadRelease, 1, 0.0f});
    machine.update();
    CHECK(pad.handAmount == 0.0f);
    strike(); // the impact first, then the touch
    strip({0.4f});
    CHECK(pad.strikePosition == doctest::Approx(0.4));
    wait();
    CHECK(pad.handAmount == 0.0f);
    strip({});

    surface.inject({hal::ControlType::Button, app::ids::kButtonPitch, 1.0f});
    strip({1.0f});
    CHECK(machine.padPitch(1) == 12.0f);
    strip({0.5f});
    CHECK(machine.padPitch(1) == 0.0f);
    strip({0.29f});
    CHECK(machine.padPitch(1) == -5.0f); // whole semitones
    CHECK(pad.strikePosition == doctest::Approx(0.4));
    strip({});
    surface.inject({hal::ControlType::Button, app::ids::kButtonPitch, 0.0f});
    strip({0.9f});
    CHECK(machine.padPitch(1) == -5.0f);

    // A finger that was already there keeps its job.
    wait();
    CHECK(pad.handAmount > 0.3f);
    surface.inject({hal::ControlType::Button, app::ids::kButtonPitch, 1.0f});
    strip({0.85f});
    machine.setNoteRepeat(true);
    CHECK(machine.padPitch(1) == -5.0f);
    CHECK(pad.handPosition == doctest::Approx(0.85));
}

TEST_CASE("Drum machine: a hi-hat's pedal is the lowest third of its strip") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    std::string error;
    REQUIRE(machine.setPadPatch(2, makeHiHat(), error));
    CHECK(machine.pedalZone(2) == doctest::Approx(1.0 / 3.0));
    CHECK(machine.pedalZone(1) == 0.0f);
    const auto& pad = machine.touchPad(2);
    auto strip = [&](std::initializer_list<float> positions) {
        hal::StripFrame f;
        for (float p : positions)
            f.touches[f.count++] = {p, 0.3f};
        surface.setStrip(2, f);
        machine.update();
    };
    auto strike = [&] {
        surface.inject({hal::ControlType::PadStrike, 2, 1.0f});
        machine.update();
    };
    auto wait = [&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        machine.update();
    };
    strip({0.1f}); // on the pedal: the foot lifted 30% of the way
    wait();
    CHECK(pad.pedalLift == doctest::Approx(0.3));
    CHECK(pad.handAmount == 0.0f); // not a hand muting the cymbal
    strip({0.1f, 0.8f}); // the stick above it: the rest of the strip is the whole cymbal
    strike();
    CHECK(pad.strikePosition == doctest::Approx(0.7));
    CHECK(pad.pedalLift == doctest::Approx(0.3));
    strip({0.0f, 0.8f}); // at the very bottom of the pedal: lifting it hardly at all, but not let go
    CHECK(pad.pedalLift > 0.0f);
    CHECK(pad.pedalLift < 0.01f);
    strip({0.8f}); // let go of the pedal: the foot drops back
    CHECK(pad.pedalLift == 0.0f);
    strip({});
    surface.inject({hal::ControlType::PadRelease, 2, 0.0f});
    machine.update();

    strip({0.2f}); // a strike landing on the pedal works the pedal and plays nothing else
    strike();
    CHECK(pad.pedalLift == doctest::Approx(0.6));
    CHECK(pad.strikePosition == doctest::Approx(0.7));
    strip({0.2f, 0.5f}); // a finger resting above the pedal mutes the cymbal
    wait();
    CHECK(pad.handAmount > 0.3f);
    CHECK(pad.handPosition == doctest::Approx(0.25));
    strip({});
    CHECK(pad.pedalLift == 0.0f);

    machine.clearPadPatch(2); // a drum again: the whole strip
    CHECK(machine.pedalZone(2) == 0.0f);
    strip({0.1f});
    wait();
    CHECK(pad.pedalLift == 0.0f);
    CHECK(pad.handPosition == doctest::Approx(0.1));
}

TEST_CASE("Drum machine: a tambourine is shaken by side motion") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    std::string error;
    REQUIRE(machine.setPadPatch(4, makeTambourine(), error));
    CHECK(machine.shakes(4));
    CHECK_FALSE(machine.shakes(1));
    surface.inject({hal::ControlType::PadSide, 4, 0.7f}); // a hand on the pad, no strike
    machine.update();
    CHECK(machine.touchPad(4).side == doctest::Approx(0.7));
    machine.clearPadPatch(4);
    CHECK_FALSE(machine.shakes(4));
}

TEST_CASE("Finger position and a resting hand are recorded and played back") {
    Rig rig;
    Song song = Song::makeDefault();
    rig.setSong(song);
    std::string error;
    auto program = compilePatch(makeHandDrum(), error);
    REQUIRE(program != nullptr);
    rig.send(cmd::setPadProgram(3, program.get()));
    rig.send(cmd::make(CommandType::Play));
    rig.send(cmd::make(CommandType::ToggleRecording));
    auto play = [&rig](float position, float hand) {
        rig.send(cmd::padControl(3, kHandPositionControl, 0.3f));
        rig.send(cmd::padControl(3, kHandAmountControl, hand));
        rig.send(cmd::noteOn(3, 0.8f));
        rig.render(2);
        rig.send(cmd::padControl(3, kPositionControl, position)); // the strip is a little later
        rig.render(8);
        rig.send(cmd::noteOff(3));
        rig.render(38);
    };
    auto levels = [&rig](std::vector<float>& out, int blocks) {
        for (int i = 0; i < blocks; ++i) {
            rig.render();
            out.push_back(*std::max_element(rig.l.begin(), rig.l.end()));
        }
    };
    rig.render();
    play(0.5f, 0.0f);
    play(0.1f, 0.9f);
    rig.send(cmd::padControl(3, kHandAmountControl, 0.4f));
    rig.render();
    rig.send(cmd::make(CommandType::TogglePause)); // stops with the hand still resting
    rig.render();

    app::TakeRecorder recorder;
    for (const EngineEvent& e : rig.events)
        recorder.apply(song, e);
    const Track* track = song.sequences[0].findTrack(0, 3);
    REQUIRE(track != nullptr);
    auto valueAt = [track](int control, std::int64_t tick) {
        const Channel* c = track->find(ChannelKind::Control, control);
        REQUIRE(c != nullptr);
        float value = 0.0f;
        for (const Point& p : c->points)
            if (p.tick <= tick)
                value = p.value;
        return value;
    };
    CHECK(valueAt(kPositionControl, 5) == 0.5f);
    CHECK(valueAt(kPositionControl, 55) == 0.1f);
    CHECK(valueAt(kHandAmountControl, 70) == 0.9f);  // stays after the note
    CHECK(valueAt(kHandAmountControl, 300) == 0.0f); // but not for ever

    // Playing it back sounds as it did: the second, muted strike dies away faster.
    rig.send(cmd::padControl(3, kHandAmountControl, 0.0f));
    rig.send(cmd::make(CommandType::AllNotesOff));
    rig.setSong(song);
    rig.send(cmd::make(CommandType::Play));
    std::vector<float> played;
    levels(played, 96);
    CHECK(played[2] > 0.05f);
    CHECK(played[50] > 0.02f);
    CHECK(played[46] / played[2] > 3.0f * (played[94] / played[50]));
}

TEST_CASE("Default kit: 8 sounds in pad order") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    app::loadKit(machine, {});
    const char* names[] = {"1 Hard Kick", "2 Soft Kick", "3 Hard Snare",   "4 Soft Snare",
                           "5 High Tom",  "6 Low Tom",   "7 Closed Hihat", "8 Open Hihat"};
    for (int pad = 0; pad < kNumPads; ++pad) {
        REQUIRE(machine.padSample(pad) != nullptr);
        CHECK(machine.padSample(pad)->name == names[pad]);
        CHECK(machine.padSample(pad)->sampleRate == 48000);
    }
}

TEST_CASE("Drum machine: function modes, and what the screen shows") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    auto press = [&](std::uint16_t id) {
        surface.inject({hal::ControlType::Button, id, 1.0f});
        surface.inject({hal::ControlType::Button, id, 0.0f});
        machine.update();
    };
    auto hold = [&](std::uint16_t id, bool down) {
        surface.inject({hal::ControlType::Button, id, down ? 1.0f : 0.0f});
        machine.update();
    };
    const auto padButton = [](int pad) { return static_cast<std::uint16_t>(app::ids::kButtonPadBase + pad); };

    CHECK(machine.screen().text == "main");
    CHECK(machine.screen().instrument); // the live picture of the instrument
    CHECK_FALSE(machine.screen().grid);
    hold(app::ids::kButtonPitch, true);
    CHECK(machine.screen().text == "pitch");
    CHECK_FALSE(machine.screen().instrument);
    hold(app::ids::kButtonPitch, false);

    press(app::ids::kButtonPadControl);
    CHECK(machine.functionMode() == app::FunctionMode::PadControl);
    CHECK(machine.screen().text == "pad control");
    CHECK(machine.controlledPad() == -1);
    press(padButton(2)); // chooses the pad instead of toggling free play
    CHECK(machine.controlledPad() == 2);
    CHECK(machine.touchPad(2).mode == app::PadMode::Sequencer);
    CHECK(machine.padButtonLit(2));
    CHECK_FALSE(machine.padButtonLit(3));
    hold(app::ids::kButtonPitch, true); // F3 does nothing here
    CHECK(machine.functionMode() == app::FunctionMode::PadControl);
    hold(app::ids::kButtonPitch, false);

    press(app::ids::kButtonEdit); // turns pad control off
    CHECK(machine.functionMode() == app::FunctionMode::Edit);
    CHECK(machine.controlledPad() == -1);
    press(app::ids::kButtonSequence);
    CHECK(machine.screen().text == "sequence");
    press(padButton(5)); // free play, as in the main mode
    CHECK(machine.touchPad(5).mode == app::PadMode::FreePlay);
    CHECK(machine.padButtonLit(5));
    press(app::ids::kButtonSequence);
    CHECK(machine.functionMode() == app::FunctionMode::Main);
    CHECK(machine.padButtonLit(5));
}

TEST_CASE("Drum machine: edit mode pages, and the strips set the values") {
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    auto hold = [&](std::uint16_t id, bool down) {
        surface.inject({hal::ControlType::Button, id, down ? 1.0f : 0.0f});
        machine.update();
    };
    auto press = [&](std::uint16_t id) {
        hold(id, true);
        hold(id, false);
    };
    auto strip = [&](int pad, std::initializer_list<float> positions) {
        hal::StripFrame f;
        for (float p : positions)
            f.touches[f.count++] = {p, 0.3f};
        surface.setStrip(pad, f);
        machine.update();
    };
    const auto padButton = [](int pad) { return static_cast<std::uint16_t>(app::ids::kButtonPadBase + pad); };

    press(app::ids::kButtonEdit);
    CHECK(machine.functionMode() == app::FunctionMode::Edit);
    CHECK_FALSE(machine.screen().grid); // no pad chosen yet
    press(padButton(1));
    CHECK(machine.editPad() == 1);
    CHECK(machine.editPage() == 0);

    // A touch on a tab opens its page; one that touches nothing does nothing.
    auto tapTab = [&](const std::string& name) {
        for (const auto& tab : machine.screen().tabs)
            if (tab.kind == app::ScreenView::Tab::Kind::Page && tab.name == name)
                return machine.touchScreen(tab.x + tab.w / 2.0f, tab.y + tab.h / 2.0f);
        return false;
    };
    auto arrow = [&](app::ScreenView::Tab::Kind kind) {
        for (const auto& tab : machine.screen().tabs)
            if (tab.kind == kind)
                return tab;
        return app::ScreenView::Tab{};
    };
    using Kind = app::ScreenView::Tab::Kind;

    // A sample pad: a page of 8, then where it stands in the room. Both tabs fit: no arrows.
    app::ScreenView view = machine.screen();
    REQUIRE(view.grid);
    REQUIRE(view.tabs.size() == 2);
    CHECK(view.tabs[0].name == "Pad");
    CHECK(view.tabs[0].open);
    CHECK(view.tabs[1].name == "Room");
    CHECK_FALSE(view.tabs[1].open);
    CHECK(view.tabs[0].y == 0.0f);
    CHECK(view.tabs[0].x == static_cast<float>(app::kSplitX)); // over the right half
    CHECK(view.tabs[0].h == static_cast<float>(app::kTabBarHeight));
    CHECK(view.cells[0].name == "Pitch");
    CHECK(view.cells[1].name == "Level");
    CHECK(std::all_of(view.cells.begin(), view.cells.end(), [](const auto& c) { return c.used; }));

    strip(1, {0.97f}); // near the top is the highest value
    CHECK(machine.padSettings(1).gain == doctest::Approx(2.0f));
    strip(1, {0.03f});
    CHECK(machine.padSettings(1).gain == 0.0f);
    strip(1, {0.5f});
    CHECK(machine.padSettings(1).gain == doctest::Approx(1.0f));
    CHECK(machine.screen().cells[1].value == doctest::Approx(0.5f));
    strip(1, {});
    strip(0, {0.71f}); // pitch: whole semitones, 3/4 of the way up = +12
    CHECK(machine.padPitch(1) == 12.0f);
    strip(0, {});
    CHECK(machine.padSettings(0).gain == 1.0f); // pad 1 itself is unchanged

    CHECK_FALSE(machine.touchScreen(700.0f, 300.0f)); // the grid, not a tab
    CHECK_FALSE(machine.touchScreen(100.0f, 20.0f));  // the instrument's half
    CHECK(tapTab("Room"));
    CHECK(machine.editPage() == 1);
    view = machine.screen();
    CHECK(view.tabs[1].open);
    CHECK(view.cells[0].name == "In\nroom");
    CHECK(view.cells[1].name == "Room\nX");
    CHECK(view.cells[3].name == "Room\nZ");
    CHECK_FALSE(view.cells[4].used);
    CHECK(machine.padSettings(1).inRoom); // every pad starts in the room
    strip(1, {0.75f}); // X: -20..20 m, in 5 cm steps; 3/4 of the way up is well right of the origin
    const float x = machine.padSettings(1).roomX;
    CHECK(x > 8.0f);
    CHECK(x < 16.0f);
    CHECK(x * 20.0f == doctest::Approx(std::round(x * 20.0f)));
    strip(1, {});
    strip(0, {0.1f}); // the bottom half: dry
    CHECK_FALSE(machine.padSettings(1).inRoom);
    strip(0, {});
    CHECK(tapTab("Pad"));
    CHECK(machine.editPage() == 0);

    // An instrument: its nodes fill the next pages, named after them.
    std::string error;
    REQUIRE(machine.setPadPatch(1, makeHandDrum(), error));
    const auto pages = app::parameterPages(machine.padPatch(1));
    CHECK(pages.size() >= 4);
    CHECK(std::all_of(pages.begin(), pages.end(),
                      [](const auto& p) { return !p.settings.empty() && p.settings.size() <= 8 && !p.name.empty(); }));
    CHECK(pages[2].name == "Head");
    CHECK(tapTab("Head"));
    CHECK(machine.editPage() == 2);
    CHECK(machine.screen().cells[0].name == "Head\nPitch");
    strip(1, {0.92f}); // its decay, at the top
    CHECK(machine.parameterValue(1, pages[2].settings[1].target) == doctest::Approx(1.0f));
    strip(1, {});

    // A crash: its cymbal's Tone has an Output of its own, beside the main one on the first page;
    // every setting has a place; and its second cymbal (the bell) and second stick are numbered.
    const SynthPatch crash = makeMediumCrash();
    const auto crashPages = app::parameterPages(&crash);
    auto onFirst = [&](const std::string& name) {
        return std::any_of(crashPages[0].settings.begin(), crashPages[0].settings.end(),
                           [&](const auto& p) { return p.name == name; });
    };
    CHECK(onFirst("Output\nLevel"));
    CHECK(onFirst("Tone\nLevel"));
    CHECK(onFirst("Tone\nPan"));
    std::size_t settings = 7; // the pad's pitch, level and pan; where it stands in the room
    for (const PatchNode& n : crash.nodes)
        settings += nodeInfo(n.type).params.size();
    CHECK(app::allParameters(&crash).size() == settings);
    auto named = [&](const std::string& name) {
        return std::any_of(crashPages.begin(), crashPages.end(), [&](const auto& p) { return p.name == name; });
    };
    CHECK(named("Cymbal"));
    CHECK(named("Cymbal 2"));
    const auto all = app::allParameters(&crash);
    CHECK(std::any_of(all.begin(), all.end(), [](const auto& p) { return p.name == "Cymbal 2\nPitch"; }));

    // A node with more settings than fit on a page gets pages of its own: the hi-hat's Stop and Swing.
    const SynthPatch hiHat = makeHiHat();
    const auto hatPages = app::parameterPages(&hiHat);
    for (const char* name : {"Stop", "Swing"}) {
        INFO(name);
        const auto first = std::find_if(hatPages.begin(), hatPages.end(),
                                        [&](const auto& p) { return p.name == std::string(name) + "\n1/2"; });
        REQUIRE(first != hatPages.end());
        REQUIRE(first + 1 != hatPages.end());
        CHECK((first + 1)->name == std::string(name) + "\n2/2");
        CHECK(first->settings.size() == 8);
        CHECK((first + 1)->settings.size() == 1);
    }
    std::size_t hatSettings = 7;
    for (const PatchNode& n : hiHat.nodes)
        hatSettings += nodeInfo(n.type).params.size();
    CHECK(app::allParameters(&hiHat).size() == hatSettings);

    // More pages than fit along the bar: arrows at its ends scroll it, and the open tab stays in view.
    REQUIRE(machine.setPadPatch(1, crash, error));
    const int count = static_cast<int>(crashPages.size());
    REQUIRE(count * app::kTabWidth > app::kScreenWidth - app::kSplitX);
    view = machine.screen();
    CHECK(view.tabs.front().kind == Kind::Back);
    CHECK_FALSE(view.tabs.front().enabled); // nothing before the first
    CHECK(view.tabs.back().kind == Kind::Forward);
    CHECK(view.tabs.back().enabled);
    CHECK(view.tabs.back().x + view.tabs.back().w == static_cast<float>(app::kScreenWidth));
    const auto inView = static_cast<int>(view.tabs.size()) - 2;
    CHECK(inView >= 3);
    CHECK(view.tabs[1].page == 0);
    for (std::size_t i = 1; i + 1 < view.tabs.size(); ++i) // side by side, between the arrows
        CHECK(view.tabs[i].x == view.tabs[i - 1].x + view.tabs[i - 1].w);
    const auto back = arrow(Kind::Back);
    CHECK_FALSE(machine.touchScreen(back.x + 5.0f, back.y + 5.0f)); // can't go back further
    const auto forward = arrow(Kind::Forward);
    const int before = machine.editPage();
    CHECK(machine.touchScreen(forward.x + 5.0f, forward.y + 5.0f));
    CHECK(machine.editTabsFrom() == 1);
    CHECK(machine.screen().tabs[1].page == 1);
    CHECK(machine.editPage() == before); // scrolling doesn't change the page
    for (int i = 0; i < count; ++i)
        machine.touchScreen(forward.x + 5.0f, forward.y + 5.0f);
    CHECK(machine.editTabsFrom() == count - inView); // up to the last
    CHECK_FALSE(arrow(Kind::Forward).enabled);
    CHECK(arrow(Kind::Back).enabled);
    CHECK(machine.screen().tabs[static_cast<std::size_t>(inView)].page == count - 1);
    CHECK(tapTab(crashPages[static_cast<std::size_t>(count - 1)].name));
    CHECK(machine.editPage() == count - 1);
    machine.openEditPage(0); // back to the first: its tab comes into view
    CHECK(machine.editTabsFrom() == 0);
    machine.openEditPage(count - 1);
    CHECK(machine.editTabsFrom() == count - inView);
    machine.openEditPage(count); // there is no such page
    CHECK(machine.editPage() == count - 1);

    // A pad button chooses another pad, and edit mode stays on; F4 turns it off.
    press(padButton(4));
    CHECK(machine.editPad() == 4);
    CHECK(machine.padButtonLit(4));
    CHECK_FALSE(machine.padButtonLit(1));
    CHECK(machine.functionMode() == app::FunctionMode::Edit);
    CHECK(machine.editPage() == 0);
    CHECK(machine.editTabsFrom() == 0);
    press(app::ids::kButtonEdit);
    CHECK(machine.functionMode() == app::FunctionMode::Main);
    CHECK(machine.screen().tabs.empty());
}

TEST_CASE("Scales go up past the octave") {
    const app::Scale& major = app::kScales[0];
    std::vector<int> notes;
    for (int i = 0; i < 8; ++i)
        notes.push_back(major.degree(i));
    CHECK(notes == std::vector<int>{0, 2, 4, 5, 7, 9, 11, 12});
    CHECK(app::kScales[6].degree(5) == 12); // minor pentatonic: 5 notes, then the octave
    CHECK(app::noteName(0) == "C4");
    CHECK(app::noteName(-3) == "A3");
}
