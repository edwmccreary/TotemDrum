// TotemDrum test app - console harness for the backend.
// Type a pad number (1-16) and Enter to play it, or one of the commands printed at start-up.

#include "totem/app/AppOptions.h"
#include "totem/app/ControlIds.h"
#include "totem/app/DrumMachine.h"
#include "totem/hal/SimControlSurface.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#include <timeapi.h>
#endif

using namespace totem;

namespace {

// Lines typed on stdin, read by a background thread so the main loop never blocks.
class ConsoleInput {
public:
    ConsoleInput()
        : thread_([this] {
              std::string line;
              while (std::getline(std::cin, line)) {
                  if (line.rfind("\xEF\xBB\xBF", 0) == 0) // UTF-8 BOM (e.g. piped from PowerShell)
                      line.erase(0, 3);
                  std::lock_guard lock(mutex_);
                  lines_.push_back(line);
              }
              eof_ = true;
          }) {
        thread_.detach(); // blocked in getline; exits with the process
    }

    bool next(std::string& line) {
        std::lock_guard lock(mutex_);
        if (lines_.empty())
            return false;
        line = std::move(lines_.front());
        lines_.pop_front();
        return true;
    }
    bool eof() const { return eof_; }

private:
    std::mutex mutex_;
    std::deque<std::string> lines_;
    std::atomic<bool> eof_{false};
    std::thread thread_;
};

void printCommands() {
    std::printf("\nCommands:\n"
                "  1-16        play a pad (simulated pad strike)\n"
                "  play, stop  transport (simulated buttons)\n"
                "  bpm N       set tempo\n"
                "  beats       toggle printing beat events\n"
                "  stats       show voices / underruns\n"
                "  q           quit\n\n");
}

} // namespace

int main(int argc, char** argv) {
    app::AppOptions options;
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

#if defined(_WIN32)
    timeBeginPeriod(1); // 1 ms sleep granularity for the control loop
#endif

    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);

    if (!machine.startAudio(options.audio, error)) {
        std::fprintf(stderr, "Audio: %s\n", error.c_str());
        return 1;
    }
    const auto& audio = machine.audioDevice();
    std::printf("Audio: %s / %s, %.0f Hz, %u frames per buffer (%.2f ms), reported latency %.2f ms\n",
                audio.apiName().c_str(), audio.deviceName().c_str(), audio.sampleRate(), audio.bufferFrames(),
                1000.0 * audio.bufferFrames() / audio.sampleRate(), audio.latencyMs());

    if (options.midiPort) {
        if (machine.openMidiInput(*options.midiPort, error))
            std::printf("MIDI in: %s (notes 36-51 play pads 1-16)\n", machine.midiInput().portName().c_str());
        else
            std::printf("MIDI in: %s\n", error.c_str());
    }

    app::loadKit(machine, options, static_cast<int>(audio.sampleRate()));

    bool printBeats = false;
    machine.setEventListener([&](const EngineEvent& e) {
        if (e.type == EventType::Beat && printBeats)
            std::printf("beat %lld\n", static_cast<long long>(e.position));
        else if (e.type == EventType::TempoChanged)
            std::printf("tempo %.1f BPM\n", e.value);
    });

    printCommands();
    ConsoleInput console;
    bool running = true;
    while (running) {
        const bool inputClosed = console.eof(); // read before draining so no line is missed
        std::string line;
        while (console.next(line)) {
            std::istringstream in(line);
            std::string word;
            in >> word;
            if (word.empty())
                continue;
            if (word == "q" || word == "quit") {
                running = false;
            } else if (word == "play" || word == "stop") {
                const auto id = word == "play" ? app::ids::kButtonPlay : app::ids::kButtonStop;
                surface.inject({hal::ControlType::Button, id, 1.0f});
                surface.inject({hal::ControlType::Button, id, 0.0f});
            } else if (word == "bpm") {
                double bpm = 0;
                if (in >> bpm)
                    machine.setTempo(bpm);
            } else if (word == "beats") {
                printBeats = !printBeats;
            } else if (word == "stats") {
                std::printf("voices %d, underruns %llu\n", machine.engine().activeVoiceCount(),
                            static_cast<unsigned long long>(audio.underruns()));
            } else if (int pad = std::atoi(word.c_str()); pad >= 1 && pad <= kNumPads) {
                surface.inject({hal::ControlType::PadStrike, static_cast<std::uint16_t>(pad - 1), 1.0f});
                surface.inject({hal::ControlType::PadRelease, static_cast<std::uint16_t>(pad - 1), 0.0f});
            } else {
                printCommands();
            }
        }
        if (inputClosed)
            running = false;
        machine.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

#if defined(_WIN32)
    timeEndPeriod(1);
#endif
    return 0;
}
