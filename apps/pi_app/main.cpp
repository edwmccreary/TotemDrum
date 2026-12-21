// TotemDrum hardware app for the Raspberry Pi 5.
// Runs headless until SIGINT/SIGTERM. The touch-screen UI will be added here.

#include "totem/app/AppOptions.h"
#include "totem/app/DrumMachine.h"
#include "totem/app/Memory.h"
#include "totem/hal/PiControlSurface.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>

using namespace totem;

namespace {
std::atomic<bool> g_quit{false};
extern "C" void onSignal(int) { g_quit = true; }
} // namespace

int main(int argc, char** argv) {
    app::AppOptions options;
    options.midiPort = ""; // open the first MIDI input by default on hardware
    std::string error;
    if (!app::parseAppOptions(argc, argv, options, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        app::printAppOptionsHelp(argv[0]);
        return 1;
    }
    if (options.showHelp) {
        app::printAppOptionsHelp(argv[0]);
        return 0;
    }
    if (options.listDevices) {
        app::printDevices();
        return 0;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    hal::PiControlSurface surface;
    app::DrumMachine machine(surface);

    if (!machine.startAudio(options.audio, error)) {
        std::fprintf(stderr, "Audio: %s\n", error.c_str());
        return 1;
    }
    const auto& audio = machine.audioDevice();
    std::printf("Audio: %s / %s, %.0f Hz, %u frames, reported latency %.2f ms\n", audio.apiName().c_str(),
                audio.deviceName().c_str(), audio.sampleRate(), audio.bufferFrames(), audio.latencyMs());

    if (machine.openMidiInput(*options.midiPort, error))
        std::printf("MIDI in: %s\n", machine.midiInput().portName().c_str());
    else
        std::printf("MIDI in: %s\n", error.c_str());

    app::Memory memory(options.memoryFolder.value_or(app::deviceMemoryFolder()), app::factorySampleFolder());
    app::startSong(machine, memory, options);

    // Control loop: poll the panel every millisecond.
    while (!g_quit) {
        machine.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::printf("Shutting down\n");
    return 0;
}
