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
    bool listDevices = false;
    bool showHelp = false;
};

// Returns false (and fills error) on a bad argument.
bool parseAppOptions(int argc, char** argv, AppOptions& options, std::string& error);
void printAppOptionsHelp(const char* programName);
void printDevices();

// Loads up to 16 WAVs from options.kitFolder (sorted by name) or, without a folder, the demo kit.
void loadKit(DrumMachine& machine, const AppOptions& options, int sampleRate);

} // namespace totem::app
