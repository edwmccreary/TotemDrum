#include "totem/app/AppOptions.h"

#include "totem/app/DrumMachine.h"
#include "totem/app/Memory.h"
#include "totem/platform/MidiInput.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace totem::app {

bool parseAppOptions(int argc, char** argv, AppOptions& o, std::string& error) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool hasValue = i + 1 < argc && argv[i + 1][0] != '-';
        auto value = [&]() -> std::string { return hasValue ? argv[++i] : std::string(); };
        auto number = [&](unsigned& out) {
            const std::string v = value();
            try {
                out = static_cast<unsigned>(std::stoul(v));
                return true;
            } catch (...) {
                error = arg + " needs a number";
                return false;
            }
        };

        if (arg == "--help" || arg == "-h") o.showHelp = true;
        else if (arg == "--list") o.listDevices = true;
        else if (arg == "--api") o.audio.api = value();
        else if (arg == "--device") o.audio.device = value();
        else if (arg == "--rate") { if (!number(o.audio.sampleRate)) return false; }
        else if (arg == "--buffer") { if (!number(o.audio.bufferFrames)) return false; }
        else if (arg == "--periods") { if (!number(o.audio.numBuffers)) return false; }
        else if (arg == "--midi") o.midiPort = value();
        else if (arg == "--kit") o.kitFolder = value();
        else if (arg == "--memory") o.memoryFolder = value();
        else {
            error = "unknown option " + arg;
            return false;
        }
    }
    return true;
}

void printAppOptionsHelp(const char* program) {
    std::printf("Usage: %s [options]\n"
                "  --list            list audio APIs, output devices and MIDI inputs\n"
                "  --api NAME        audio API (wasapi, asio | alsa, jack)\n"
                "  --device TEXT     output device whose name contains TEXT (default: automatic, following\n"
                "                    what is plugged in: headphones, else a TV over HDMI, else the default)\n"
                "  --rate HZ         sample rate (default 48000)\n"
                "  --buffer FRAMES   buffer size (default 128)\n"
                "  --periods N       number of buffers, ALSA (default 2)\n"
                "  --midi [TEXT]     open a MIDI input (first port, or one whose name contains TEXT)\n"
                "  --kit FOLDER      load WAV files from FOLDER onto pads 1-8, after the default song\n"
                "  --memory FOLDER   the internal memory: presets, songs, samples and the default song\n"
                "                    (default: memory in the project folder; ~/TotemDrum on the drum machine)\n",
                program);
}

void printDevices() {
    for (const auto& api : platform::AudioDevice::availableApis()) {
        std::printf("Audio API: %s\n", api.c_str());
        for (const auto& d : platform::AudioDevice::listOutputDevices(api)) {
            const char* kind = d.kind == platform::OutputKind::Headphones ? ", headphones"
                               : d.kind == platform::OutputKind::Display  ? ", TV / display"
                               : d.kind == platform::OutputKind::Speakers ? ", speakers"
                                                                          : "";
            std::printf("  %s%s  (%u ch, %u Hz%s)\n", d.isDefault ? "* " : "  ", d.name.c_str(), d.outputChannels,
                        d.preferredSampleRate, kind);
        }
        if (const std::string automatic = platform::AudioDevice::preferredOutput(api); !automatic.empty())
            std::printf("  automatic choice now: %s\n", automatic.c_str());
    }
    std::printf("MIDI inputs:\n");
    for (const auto& p : platform::MidiInput::listPorts())
        std::printf("    %s\n", p.c_str());
}

void loadKit(DrumMachine& machine, const AppOptions& options) {
    const std::filesystem::path folder = options.kitFolder.value_or(TOTEM_DEFAULT_KIT_DIR);
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (entry.is_regular_file() && ext == ".wav")
            files.push_back(entry.path());
    }
    if (ec)
        std::printf("Cannot read kit folder %s: %s\n", folder.string().c_str(), ec.message().c_str());
    std::sort(files.begin(), files.end());

    for (int pad = 0; pad < kNumPads && pad < static_cast<int>(files.size()); ++pad) {
        std::string error;
        if (machine.loadSample(pad, files[static_cast<std::size_t>(pad)], error))
            std::printf("Pad %2d: %s\n", pad + 1, files[static_cast<std::size_t>(pad)].filename().string().c_str());
        else
            std::printf("Pad %2d: failed to load %s (%s)\n", pad + 1,
                        files[static_cast<std::size_t>(pad)].filename().string().c_str(), error.c_str());
    }
    if (!options.kitFolder) {
        // The closed hihat (pad 7) cuts off the open one (pad 8), and the other way round.
        machine.setPadParam(6, PadParam::ChokeGroup, 1);
        machine.setPadParam(7, PadParam::ChokeGroup, 1);
    }
}

std::filesystem::path factorySampleFolder() { return TOTEM_DEFAULT_KIT_DIR; }

std::filesystem::path projectMemoryFolder() { return TOTEM_PROJECT_MEMORY_DIR; }

std::filesystem::path deviceMemoryFolder() {
#if defined(_WIN32)
    return projectMemoryFolder(); // the drum machine runs Linux
#else
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home != nullptr ? home : ".") / "TotemDrum";
#endif
}

void startSong(DrumMachine& machine, Memory& memory, const AppOptions& options) {
    std::string error;
    if (!memory.prepare(error)) {
        std::printf("Memory %s: %s\n", memory.root().string().c_str(), error.c_str());
        return;
    }
    if (memory.loadDefaultSong(machine, error))
        std::printf("Song: %s%s%s\n", memory.songName().c_str(), error.empty() ? "" : " - ", error.c_str());
    else
        std::printf("Default song: %s\n", error.c_str());
    for (int pad = 0; pad < kNumPads; ++pad)
        std::printf("Pad %d: %s\n", pad + 1, machine.padSoundName(pad).c_str());
    if (options.kitFolder)
        loadKit(machine, options);
}

} // namespace totem::app
