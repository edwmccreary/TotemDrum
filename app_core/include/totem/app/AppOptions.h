#pragma once

#include "totem/platform/AudioDevice.h"

#include <filesystem>
#include <optional>
#include <string>

namespace totem::app {

class DrumMachine;

// Command-line options shared by every app.
struct AppOptions {
    platform::AudioDeviceConfig audio;
    std::optional<std::string> midiPort;  // --midi [hint]
    std::optional<std::filesystem::path> kitFolder;
    std::optional<std::filesystem::path> memoryFolder; // --memory: the internal memory (see Memory.h)
    bool listDevices = false;
    bool showHelp = false;
};

// Returns false (and fills error) on a bad argument.
bool parseAppOptions(int argc, char** argv, AppOptions& options, std::string& error);
void printAppOptionsHelp(const char* programName);
void printDevices();

// Loads up to 8 WAVs (sorted by name) from options.kitFolder, or the default kit if not given.
void loadKit(DrumMachine& machine, const AppOptions& options);

// The default kit's folder: its WAVs fill the internal memory's samples the first time.
std::filesystem::path factorySampleFolder();
// Where the internal memory is unless --memory says: in the project folder (the desktop test app),
// or ~/TotemDrum (the drum machine itself).
std::filesystem::path projectMemoryFolder();
std::filesystem::path deviceMemoryFolder();

// Opens the internal memory and loads the default song, then the --kit samples if given. Says
// what it did on the console.
class Memory;
void startSong(DrumMachine& machine, Memory& memory, const AppOptions& options);

} // namespace totem::app
