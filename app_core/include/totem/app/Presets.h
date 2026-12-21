#pragma once

#include "totem/engine/Effects.h"
#include "totem/engine/PadSettings.h"
#include "totem/engine/Room.h"
#include "totem/engine/synth/SynthPatch.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace totem::app {

class DrumMachine;

// What one pad plays and how: a calculated instrument or a sample, with the pad's own settings
// (level, pan, pitch, envelope, choke group, play mode), its place in the room and its effects.
struct InstrumentPreset {
    std::string name;
    std::optional<SynthPatch> patch; // a calculated instrument...
    std::filesystem::path sample;    // ...or a sample: its WAV file. Neither: the pad is silent
    PadSettings settings;
    PadEffects effects{};
};

// The room: its size, walls, origin point and listener. Not whether it is heard on headphones:
// that follows the output (see DrumMachine::setListening()).
struct RoomPreset {
    std::string name;
    RoomSettings settings;
};

// --- Files (JSON) ---
// An instrument file names its sample by file name only; the sample is in the folder `samples`
// given when it is read (the internal memory's samples folder for a preset, the song's own for an
// instrument of a song).
std::string instrumentToJson(const InstrumentPreset& preset, const std::string& sampleFile);
bool instrumentFromJson(const std::string& text, const std::filesystem::path& samples, InstrumentPreset& preset,
                        std::string& error);
std::string roomToJson(const RoomPreset& preset);
bool roomFromJson(const std::string& text, RoomPreset& preset, std::string& error);

// --- A drum machine's pads and room ---
InstrumentPreset padInstrument(const DrumMachine& machine, int pad); // what the pad plays now
// Makes the pad play the preset, with its settings and place in the room. A sample that can't be
// read leaves the pad silent, with the preset's settings, and returns false.
bool usePadInstrument(DrumMachine& machine, int pad, const InstrumentPreset& preset, std::string& error);
RoomPreset machineRoom(const DrumMachine& machine, std::string name);
void useRoom(DrumMachine& machine, const RoomPreset& preset);

// --- Ready-made ---
// The built-in calculated instruments, each in its own place in the room: the eight of the default
// song stand in an arc in front of the listener, in the order of defaultSongInstruments().
std::vector<InstrumentPreset> factoryInstruments();
std::vector<RoomPreset> factoryRooms(); // the first is the default song's
// The instruments of the default song, pads 1-8 (names of factory instruments).
std::vector<std::string> defaultSongInstruments();
// A place in that arc, for pad 0..7, at a height.
RoomVec arcPlace(int pad, float height);

} // namespace totem::app
