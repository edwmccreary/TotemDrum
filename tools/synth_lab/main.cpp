// Synth lab: plays the ready-made instruments without audio hardware.
//
//   totem_synth_lab                 speed test: how much of one processor core 8 pads need
//   totem_synth_lab FOLDER          also writes WAV files of each instrument to FOLDER
//   totem_synth_lab FILE.wav hihat SETTING VALUE ...
//                                   writes the hi-hat demo with its top cymbal's settings changed,
//                                   SETTING by number (param::body, param::cymbal), VALUE in its unit
//
// Run the speed test on the Raspberry Pi to see how much room there is for more.

#include "totem/engine/Denormals.h"
#include "totem/engine/synth/SynthPatch.h"
#include "totem/engine/synth/SynthProgram.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <cstdlib>
#include <vector>

using namespace totem;

namespace {

constexpr int kRate = 48000;
constexpr int kBufferFrames = 64;

struct Stereo {
    std::vector<float> l, r;
    void grow(int frames) {
        l.resize(l.size() + static_cast<std::size_t>(frames));
        r.resize(r.size() + static_cast<std::size_t>(frames));
    }
};

std::unique_ptr<SynthProgram> compiled(const SynthPatch& patch) {
    std::string error;
    auto program = compilePatch(patch, error);
    if (program == nullptr) {
        std::fprintf(stderr, "%s: %s\n", patch.name.c_str(), error.c_str());
        std::exit(1);
    }
    program->prepare(kRate);
    return program;
}

void play(SynthProgram& program, const SynthProgram::RenderParams& params, Stereo& out, double seconds) {
    const auto start = out.l.size();
    const int frames = static_cast<int>(seconds * kRate);
    out.grow(frames);
    program.render(params, out.l.data() + start, out.r.data() + start, frames);
}

void writeWav(const std::filesystem::path& path, const Stereo& s) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&f](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&f](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const auto bytes = static_cast<std::uint32_t>(s.l.size() * 4);
    f << "RIFF";
    u32(36 + bytes);
    f << "WAVEfmt ";
    u32(16);
    u16(1);
    u16(2);
    u32(kRate);
    u32(kRate * 4);
    u16(4);
    u16(16);
    f << "data";
    u32(bytes);
    for (std::size_t i = 0; i < s.l.size(); ++i)
        for (float x : {s.l[i], s.r[i]})
            u16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(std::clamp(x, -1.0f, 1.0f) * 32767.0f))));
    std::printf("wrote %s\n", path.string().c_str());
}

// Strikes from the centre to the edge, then soft to loud, then with a hand resting on it.
Stereo demo(const SynthPatch& patch) {
    auto program = compiled(patch);
    SynthProgram::RenderParams p;
    Stereo out;
    for (float position : {0.5f, 0.4f, 0.3f, 0.2f, 0.1f, 0.02f}) {
        p.controls.position = position;
        program->strike(0.8f);
        play(*program, p, out, 0.7);
    }
    p.controls.position = 0.3f;
    for (float velocity : {0.1f, 0.25f, 0.4f, 0.6f, 0.8f, 1.0f}) {
        program->strike(velocity);
        play(*program, p, out, 0.5);
    }
    p.controls.handAmount = 0.7f;
    for (float hand : {0.5f, 0.65f, 0.8f, 0.95f}) {
        p.controls.handPosition = hand;
        program->strike(0.8f);
        play(*program, p, out, 0.5);
    }
    p.controls.handAmount = 0.0f;
    play(*program, p, out, 1.0);
    return out;
}

// Hi-hat: closed eighth notes, then open, half open, the pedal alone, an open note closed by the
// pedal, and strikes from the bell to the edge.
Stereo hiHatDemo(const SynthPatch& patch) {
    auto program = compiled(patch);
    SynthProgram::RenderParams p;
    Stereo out;
    auto hit = [&](float velocity, double seconds) {
        program->strike(velocity);
        play(*program, p, out, seconds);
    };
    auto pedal = [&](float down, double seconds) {
        p.controls.pedal = down;
        program->wake();
        play(*program, p, out, seconds);
    };
    p.controls.position = 0.7f;
    pedal(0.7f, 0.3);
    for (int i = 0; i < 8; ++i)
        hit(i % 2 == 0 ? 0.85f : 0.5f, 0.2);
    pedal(0.0f, 0.3);
    hit(0.8f, 1.5);
    for (float down : {0.25f, 0.3f, 0.35f}) { // half open: sizzle
        pedal(down, 0.2);
        hit(0.8f, 0.8);
    }
    pedal(0.0f, 0.5);
    for (int i = 0; i < 4; ++i) { // the pedal alone
        pedal(1.0f, 0.25);
        pedal(0.0f, 0.25);
    }
    hit(0.9f, 0.4); // open, then closed by the pedal
    pedal(1.0f, 0.6);
    pedal(0.0f, 0.3);
    p.controls.pedal = 0.7f;
    for (float position : {0.05f, 0.3f, 0.6f, 0.9f}) { // closed, from the bell to the edge
        p.controls.position = position;
        hit(0.8f, 0.4);
    }
    play(*program, p, out, 0.5);
    return out;
}

// Kick: centre, soft to hard; centre to rim; buried (the pad held pressed); then a beat.
Stereo kickDemo(const SynthPatch& patch) {
    auto program = compiled(patch);
    SynthProgram::RenderParams p;
    Stereo out;
    p.controls.position = 0.0f;
    for (float velocity : {0.2f, 0.4f, 0.6f, 0.8f, 1.0f}) {
        program->strike(velocity);
        play(*program, p, out, 0.8);
    }
    for (float position : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        p.controls.position = position;
        program->strike(0.8f);
        play(*program, p, out, 0.8);
    }
    p.controls.position = 0.1f;
    for (float press : {0.0f, 0.3f, 0.6f, 1.0f}) {
        p.controls.pressure = press;
        program->strike(0.8f);
        play(*program, p, out, 0.8);
        p.controls.pressure = 0.0f;
    }
    for (int beat = 0; beat < 8; ++beat) { // four on the floor at 120 bpm
        program->strike(beat % 2 == 0 ? 0.9f : 0.7f);
        play(*program, p, out, 0.5);
    }
    play(*program, p, out, 1.0);
    return out;
}

void speedTest(const SynthPatch& patch) {
    constexpr int kPads = 8;
    constexpr double kSeconds = 10.0;
    std::vector<std::unique_ptr<SynthProgram>> pads;
    for (int i = 0; i < kPads; ++i)
        pads.push_back(compiled(patch));
    std::vector<float> l(kBufferFrames), r(kBufferFrames);
    SynthProgram::RenderParams p;
    p.controls.pedal = patch.findType(NodeType::Pedal) != nullptr ? 0.7f : 0.0f; // closed: the most work
    const ScopedNoDenormals noDenormals;
    using Clock = std::chrono::steady_clock;
    double worst = 0.0;
    const int buffers = static_cast<int>(kSeconds * kRate / kBufferFrames);
    const auto start = Clock::now();
    for (int b = 0; b < buffers; ++b) {
        const auto t = Clock::now();
        for (int i = 0; i < kPads; ++i) {
            if (b % 94 == i * 10) // every pad struck 8 times a second
                pads[static_cast<std::size_t>(i)]->strike(0.9f);
            p.controls.position = 0.2f + 0.001f * static_cast<float>(b % 94); // a moving finger
            pads[static_cast<std::size_t>(i)]->render(p, l.data(), r.data(), kBufferFrames);
        }
        worst = std::max(worst, std::chrono::duration<double>(Clock::now() - t).count());
    }
    const double total = std::chrono::duration<double>(Clock::now() - start).count();
    std::printf("%-12s 8 pads: %5.2f%% of one core; slowest %d-frame buffer %5.1f%% of the time available\n",
                patch.name.c_str(), 100.0 * total / kSeconds, kBufferFrames, 100.0 * worst * kRate / kBufferFrames);
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[2]) == "hihat") { // the hi-hat demo with changed cymbal settings
        SynthPatch patch = makeHiHat();
        const auto* top = patch.findType(NodeType::Cymbal);
        for (int i = 3; i + 1 < argc; i += 2)
            patch.set(top->id, std::atoi(argv[i]), static_cast<float>(std::atof(argv[i + 1])));
        writeWav(std::filesystem::path(argv[1]), hiHatDemo(patch));
        std::printf("wrote %s\n", argv[1]);
        return 0;
    }
    for (const SynthPatch& patch : {makeHandDrum(), makeMarimba(), makeTablaDayan(), makeTablaBayan(), makeSnare(), makeRockKick(), makeJazzKick(), makeHiHat()}) {
        speedTest(patch);
        if (argc > 1) {
            std::filesystem::create_directories(argv[1]);
            const bool hiHat = patch.findType(NodeType::Pedal) != nullptr;
            const bool kick = std::count_if(patch.nodes.begin(), patch.nodes.end(),
                                            [](const PatchNode& n) { return n.type == NodeType::Head; }) == 2;
            writeWav(std::filesystem::path(argv[1]) / (patch.name + ".wav"),
                     hiHat ? hiHatDemo(patch) : kick ? kickDemo(patch) : demo(patch));
        }
    }
    return 0;
}
