#include "totem/app/AppOptions.h"
#include "totem/app/DrumMachine.h"
#include "totem/app/Memory.h"
#include "totem/app/Presets.h"
#include "totem/hal/SimControlSurface.h"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace totem;
namespace fs = std::filesystem;

namespace {

// A fresh internal memory in the temp folder, removed afterwards.
struct TempMemory {
    fs::path root;
    TempMemory() {
        root = fs::temp_directory_path() /
               ("totem_memory_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    }
    ~TempMemory() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

std::string readText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void checkSamePatch(const SynthPatch& a, const SynthPatch& b) {
    REQUIRE(a.nodes.size() == b.nodes.size());
    for (std::size_t i = 0; i < a.nodes.size(); ++i) {
        CHECK(a.nodes[i].id == b.nodes[i].id);
        CHECK(a.nodes[i].type == b.nodes[i].type);
        CHECK(a.nodes[i].x == doctest::Approx(b.nodes[i].x));
        CHECK(a.nodes[i].y == doctest::Approx(b.nodes[i].y));
        for (std::size_t p = 0; p < kMaxNodeParams; ++p)
            CHECK(a.nodes[i].params[p] == doctest::Approx(b.nodes[i].params[p]).epsilon(1e-5));
    }
    REQUIRE(a.links.size() == b.links.size());
    for (std::size_t i = 0; i < a.links.size(); ++i) {
        CHECK(a.links[i].from == b.links[i].from);
        CHECK(a.links[i].fromOutput == b.links[i].fromOutput);
        CHECK(a.links[i].to == b.links[i].to);
        if (nodeInfo(a.findNode(a.links[i].from)->type).outputs[a.links[i].fromOutput].kind == PortKind::Control)
            CHECK(a.links[i].toParam == b.links[i].toParam);
        CHECK(a.links[i].amount == doctest::Approx(b.links[i].amount));
    }
}

} // namespace

TEST_CASE("Presets: every built-in instrument and room reads back as it was written") {
    for (const app::InstrumentPreset& preset : app::factoryInstruments()) {
        CAPTURE(preset.name);
        const std::string text = app::instrumentToJson(preset, {});
        app::InstrumentPreset back;
        std::string error;
        REQUIRE_MESSAGE(app::instrumentFromJson(text, {}, back, error), error);
        CHECK(back.name == preset.name);
        REQUIRE(back.patch);
        checkSamePatch(*preset.patch, *back.patch);
        CHECK(back.settings.inRoom == preset.settings.inRoom);
        CHECK(back.settings.roomX == doctest::Approx(preset.settings.roomX));
        CHECK(back.settings.roomY == doctest::Approx(preset.settings.roomY));
        CHECK(back.settings.roomZ == doctest::Approx(preset.settings.roomZ));
        CHECK(app::instrumentToJson(back, {}) == text); // and writes the same again
    }
    // The pad settings and a sample.
    app::InstrumentPreset sample;
    sample.name = "Clap";
    sample.sample = "C:/somewhere/Clap.wav";
    sample.settings = {.gain = 0.7f, .pan = -0.3f, .tuneSemitones = 5.0f, .attackMs = 2.0f, .releaseMs = 120.0f,
                       .velocitySensitivity = 0.4f, .pressureToGain = 0.6f, .chokeGroup = 3,
                       .playMode = PlayMode::OneShot, .inRoom = false, .roomX = 1.5f, .roomY = -2.0f, .roomZ = 0.25f};
    app::InstrumentPreset back;
    std::string error;
    REQUIRE(app::instrumentFromJson(app::instrumentToJson(sample, "Clap.wav"), "D:/song/samples", back, error));
    CHECK_FALSE(back.patch);
    CHECK(back.sample == fs::path("D:/song/samples/Clap.wav"));
    CHECK(back.settings.gain == doctest::Approx(0.7f));
    CHECK(back.settings.pan == doctest::Approx(-0.3f));
    CHECK(back.settings.tuneSemitones == 5.0f);
    CHECK(back.settings.attackMs == doctest::Approx(2.0f));
    CHECK(back.settings.releaseMs == doctest::Approx(120.0f));
    CHECK(back.settings.velocitySensitivity == doctest::Approx(0.4f));
    CHECK(back.settings.pressureToGain == doctest::Approx(0.6f));
    CHECK(back.settings.chokeGroup == 3);
    CHECK(back.settings.playMode == PlayMode::OneShot);
    CHECK_FALSE(back.settings.inRoom);
    CHECK(back.settings.roomZ == doctest::Approx(0.25f));

    for (const app::RoomPreset& room : app::factoryRooms()) {
        app::RoomPreset r;
        REQUIRE(app::roomFromJson(app::roomToJson(room), r, error));
        CHECK(r.name == room.name);
        CHECK(r.settings.width == room.settings.width);
        CHECK(r.settings.depth == room.settings.depth);
        CHECK(r.settings.height == room.settings.height);
        CHECK(r.settings.bounce == room.settings.bounce);
        CHECK(r.settings.tone == room.settings.tone);
        CHECK(r.settings.listener.y == room.settings.listener.y);
    }
}

TEST_CASE("Presets: files that aren't right are refused, saying why") {
    app::InstrumentPreset preset;
    app::RoomPreset room;
    std::string error;
    CHECK_FALSE(app::instrumentFromJson("not json at all", {}, preset, error));
    CHECK_FALSE(error.empty());
    error.clear();
    CHECK_FALSE(app::instrumentFromJson(app::roomToJson(app::factoryRooms()[0]), {}, preset, error)); // a room
    CHECK(error.find("instrument") != std::string::npos);
    CHECK_FALSE(app::roomFromJson(app::instrumentToJson(app::factoryInstruments()[0], {}), room, error));
    CHECK_FALSE(app::instrumentFromJson(
        R"({"kind": "TotemDrum instrument", "version": 1, "name": "x", "sound": "instrument",
            "nodes": [{"id": 1, "type": "Kazoo"}]})",
        {}, preset, error));
    CHECK(error.find("Kazoo") != std::string::npos);
    CHECK_FALSE(app::instrumentFromJson(R"({"kind": "TotemDrum instrument", "version": 99})", {}, preset, error));
    CHECK(error.find("newer") != std::string::npos);

    // Values out of range are kept in it; missing ones are as new.
    REQUIRE(app::roomFromJson(R"({"kind": "TotemDrum room", "version": 1, "width": 500})", room, error));
    CHECK(room.settings.width == roomParamRange(RoomParam::Width).max);
    CHECK(room.settings.depth == RoomSettings{}.depth);
}

TEST_CASE("Memory: names typed by the player make safe file names") {
    CHECK(app::Memory::fileName("  My Song  ") == "My Song");
    CHECK(app::Memory::fileName("a/b\\c:d?") == "a-b-c-d-");
    CHECK(app::Memory::fileName("Ends with dots...") == "Ends with dots");
    CHECK(app::Memory::fileName("con") == "con_");
    CHECK(app::Memory::fileName("   ").empty());
    CHECK(app::Memory::fileName("Café") == "Café");
}

TEST_CASE("Memory: the first time it is filled, and the default song plays the eight instruments in order") {
    TempMemory temp;
    app::Memory memory(temp.root, app::factorySampleFolder());
    std::string error;
    REQUIRE_MESSAGE(memory.prepare(error), error);
    for (const char* folder : {"presets/instruments", "presets/rooms", "songs", "sequences", "samples", "default song"})
        CHECK_MESSAGE(fs::is_directory(temp.root / folder), folder);

    const auto instruments = memory.instrumentPresets();
    for (const char* name : {"Rock Kick", "Jazz Kick", "Snare", "Hi-Hat", "Hand Drum", "Tabla Dayan", "Tabla Bayan",
                             "Headless Double", "Marimba", "Tambourine", "Hard Kick", "Open Hihat"})
        CHECK_MESSAGE(std::find(instruments.begin(), instruments.end(), name) != instruments.end(), name);
    CHECK(memory.roomPresets().size() == app::factoryRooms().size());
    CHECK(fs::exists(temp.root / "samples" / "1 Hard Kick.wav"));
    CHECK(fs::exists(temp.root / "default song" / "song.json"));
    CHECK(fs::exists(temp.root / "default song" / "room.json"));
    CHECK(fs::exists(temp.root / "default song" / "instruments" / "Pad 1 - Rock Kick.json"));
    CHECK(fs::exists(temp.root / "default song" / "instruments" / "Pad 8 - Headless Double.json"));
    CHECK(memory.songs().empty());

    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    REQUIRE(memory.loadDefaultSong(machine, error));
    CHECK(error.empty());
    CHECK(memory.songName() == app::Memory::kDefaultSong);
    const auto names = app::defaultSongInstruments();
    REQUIRE(names.size() == 8);
    CHECK(names[0] == "Rock Kick");
    CHECK(names[3] == "Hi-Hat");
    CHECK(names[5] == "Tabla Dayan");
    CHECK(names[7] == "Headless Double");
    for (int pad = 0; pad < kNumPads; ++pad) {
        CAPTURE(pad);
        REQUIRE(machine.padPatch(pad) != nullptr);
        CHECK(machine.padSoundName(pad) == names[static_cast<std::size_t>(pad)]);
        CHECK(machine.padSettings(pad).inRoom);
    }
    CHECK(memory.roomName() == "Studio");
    // Each in its own place: the arc in front of the listener.
    CHECK(machine.padSettings(0).roomX < machine.padSettings(7).roomX);
    CHECK(machine.padSettings(0).roomZ < machine.padSettings(7).roomZ);

    // Opening it again changes nothing that is there.
    const std::string song = readText(temp.root / "default song" / "song.json");
    app::Memory again(temp.root, app::factorySampleFolder());
    REQUIRE(again.prepare(error));
    CHECK(readText(temp.root / "default song" / "song.json") == song);
}

TEST_CASE("Memory: a song keeps its own copies; the presets they came from don't change") {
    TempMemory temp;
    app::Memory memory(temp.root, app::factorySampleFolder());
    std::string error;
    REQUIRE(memory.prepare(error));
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    REQUIRE(memory.loadDefaultSong(machine, error));

    // Pad 2 gets the marimba preset, and pad 4 a sample preset.
    const fs::path marimbaFile = temp.root / "presets" / "instruments" / "Marimba.json";
    const std::string marimbaPreset = readText(marimbaFile);
    REQUIRE(memory.loadInstrument(machine, 1, "Marimba", error));
    CHECK(machine.padSoundName(1) == "Marimba");
    CHECK(machine.padSettings(1).roomY == doctest::Approx(1.5f)); // the preset carries its place
    REQUIRE_MESSAGE(memory.loadInstrument(machine, 3, "Open Hihat", error), error);
    CHECK(machine.padPatch(3) == nullptr);
    REQUIRE(machine.padSample(3) != nullptr);
    CHECK(machine.padSoundName(3) == "Open Hihat");
    CHECK(machine.padSettings(3).chokeGroup == 1);

    // Change them in the song.
    const SynthPatch* marimba = machine.padPatch(1);
    REQUIRE(marimba != nullptr);
    const PatchNode* bar = marimba->findType(NodeType::Bar);
    REQUIRE(bar != nullptr);
    const LevelTarget decay{LevelTarget::Kind::Node, PadParam::Gain, bar->id, static_cast<std::uint8_t>(param::body::Decay)};
    machine.setParameterValue(1, decay, 0.9f);
    machine.setPadParam(3, PadParam::Gain, 0.5f);
    machine.setRoomParam(RoomParam::Width, 9.0f);

    // Nothing is written until the song is saved.
    CHECK_FALSE(fs::exists(temp.root / "default song" / "instruments" / "Pad 2 - Marimba.json"));
    REQUIRE_MESSAGE(memory.saveSongAs(machine, "My Song", error), error);
    CHECK(memory.songName() == "My Song");
    CHECK(memory.songs() == std::vector<std::string>{"My Song"});
    const fs::path song = temp.root / "songs" / "My Song";
    CHECK(fs::exists(song / "song.json"));
    CHECK(fs::exists(song / "instruments" / "Pad 2 - Marimba.json"));
    CHECK(fs::exists(song / "instruments" / "Pad 4 - Open Hihat.json"));
    CHECK(fs::exists(song / "samples" / "8 Open Hihat.wav")); // the sample, copied in
    CHECK(fs::is_directory(song / "sequences"));
    CHECK(readText(marimbaFile) == marimbaPreset); // the preset is as it was
    // The default song is as it was too.
    CHECK(fs::exists(temp.root / "default song" / "instruments" / "Pad 2 - Jazz Kick.json"));

    // Another drum machine loads the song as it was saved.
    hal::SimControlSurface surface2;
    app::DrumMachine other(surface2);
    REQUIRE(memory.loadSong(other, "My Song", error));
    CHECK(error.empty());
    CHECK(other.padSoundName(1) == "Marimba");
    CHECK(other.parameterValue(1, decay) == doctest::Approx(0.9f).epsilon(1e-4));
    CHECK(other.padSoundName(3) == "Open Hihat");
    CHECK(other.padSettings(3).gain == doctest::Approx(0.5f));
    CHECK(other.padSamplePath(3).parent_path() == song / "samples"); // the song's own copy
    CHECK(other.roomSettings().width == 9.0f);
    CHECK(other.padSoundName(0) == "Rock Kick");

    // Pad 4 back to an instrument: saving drops the copy of the sample the song no longer uses.
    REQUIRE(memory.loadInstrument(other, 3, "Snare", error));
    REQUIRE(memory.saveSong(other, error));
    CHECK_FALSE(fs::exists(song / "samples" / "8 Open Hihat.wav"));
    CHECK_FALSE(fs::exists(song / "instruments" / "Pad 4 - Open Hihat.json"));
    CHECK(fs::exists(song / "instruments" / "Pad 4 - Snare.json"));

    // Loading the default song again: back as it was, without the changes.
    REQUIRE(memory.loadSong(other, app::Memory::kDefaultSong, error));
    CHECK(other.padSoundName(1) == "Jazz Kick");
    CHECK(other.roomSettings().width == RoomSettings{}.width);
}

TEST_CASE("Memory: instrument and room presets are saved with their names") {
    TempMemory temp;
    app::Memory memory(temp.root, app::factorySampleFolder());
    std::string error;
    REQUIRE(memory.prepare(error));
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    REQUIRE(memory.loadDefaultSong(machine, error));

    machine.setPadParam(2, PadParam::Tune, 3.0f);
    CHECK_FALSE(memory.instrumentExists("Tight Snare"));
    REQUIRE(memory.saveInstrumentAs(machine, 2, "Tight Snare", error));
    CHECK(memory.instrumentExists("Tight Snare"));
    CHECK(machine.padSoundName(2) == "Tight Snare"); // the pad's instrument is that preset now
    REQUIRE(memory.loadInstrument(machine, 5, "Tight Snare", error));
    CHECK(machine.padSoundName(5) == "Tight Snare");
    CHECK(machine.padPitch(5) == 3.0f);

    // A sample from a song is copied into the memory's samples for the preset.
    hal::SimControlSurface surface2;
    app::DrumMachine machine2(surface2);
    REQUIRE(machine2.loadSample(0, app::factorySampleFolder() / "4 Soft Snare.wav", error));
    REQUIRE(memory.saveInstrumentAs(machine2, 0, "Brush", error));
    CHECK(machine2.padSoundName(0) == "Brush");
    CHECK(machine2.padSamplePath(0).parent_path() == temp.root / "samples");

    CHECK_FALSE(memory.saveInstrumentAs(machine2, 1, "Nothing", error)); // pad 2 plays nothing
    CHECK_FALSE(memory.saveInstrumentAs(machine, 0, "  ", error));       // no name

    machine.setRoomParam(RoomParam::Height, 7.0f);
    REQUIRE(memory.saveRoomAs(machine, "Tall", error));
    CHECK(memory.roomName() == "Tall");
    REQUIRE(memory.loadRoom(machine2, "Tall", error));
    CHECK(machine2.roomSettings().height == 7.0f);
    REQUIRE(memory.loadRoom(machine2, "Concert Hall", error));
    CHECK(machine2.roomSettings().width == 28.0f);
    CHECK_FALSE(memory.loadRoom(machine2, "No Such Room", error));
    CHECK_FALSE(memory.loadSong(machine2, "No Such Song", error));
}
