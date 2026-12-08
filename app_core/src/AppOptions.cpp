#include "totem/app/AppOptions.h"

#include "totem/app/DemoKit.h"
#include "totem/app/DrumMachine.h"
#include "totem/platform/MidiInput.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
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
                "  --device TEXT     output device whose name contains TEXT\n"
                "  --rate HZ         sample rate (default 48000)\n"
                "  --buffer FRAMES   buffer size (default 128)\n"
                "  --periods N       number of buffers, ALSA (default 2)\n"
                "  --midi [TEXT]     open a MIDI input (first port, or one whose name contains TEXT)\n"
                "  --kit FOLDER      load WAV files from FOLDER onto pads 1-16 (default: built-in demo kit)\n",
                program);
}

void printDevices() {
    for (const auto& api : platform::AudioDevice::availableApis()) {
        std::printf("Audio API: %s\n", api.c_str());
        for (const auto& d : platform::AudioDevice::listOutputDevices(api))
            std::printf("  %s%s  (%u ch, %u Hz)\n", d.isDefault ? "* " : "  ", d.name.c_str(), d.outputChannels,
                        d.preferredSampleRate);
    }
    std::printf("MIDI inputs:\n");
    for (const auto& p : platform::MidiInput::listPorts())
        std::printf("    %s\n", p.c_str());
}

void loadKit(DrumMachine& machine, const AppOptions& options, int sampleRate) {
    if (!options.kitFolder) {
        const auto kit = makeDemoKit(sampleRate);
        for (std::size_t i = 0; i < kit.size(); ++i)
            machine.setPadSample(static_cast<int>(i), kit[i]);
        // Closed hat (pad 3) chokes open hat (pad 4).
        machine.setPadParam(2, PadParam::ChokeGroup, 1);
        machine.setPadParam(3, PadParam::ChokeGroup, 1);
        std::printf("Loaded demo kit: 1 kick, 2 snare, 3 closed hat, 4 open hat\n");
        return;
    }

    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(*options.kitFolder, ec)) {
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (entry.is_regular_file() && ext == ".wav")
            files.push_back(entry.path());
    }
    if (ec)
        std::printf("Cannot read kit folder: %s\n", ec.message().c_str());
    std::sort(files.begin(), files.end());

    for (int pad = 0; pad < kNumPads && pad < static_cast<int>(files.size()); ++pad) {
        std::string error;
        if (machine.loadSample(pad, files[static_cast<std::size_t>(pad)], error))
            std::printf("Pad %2d: %s\n", pad + 1, files[static_cast<std::size_t>(pad)].filename().string().c_str());
        else
            std::printf("Pad %2d: failed to load %s (%s)\n", pad + 1,
                        files[static_cast<std::size_t>(pad)].filename().string().c_str(), error.c_str());
    }
}

} // namespace totem::app
