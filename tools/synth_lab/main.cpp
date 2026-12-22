// Synth lab: plays the ready-made instruments without audio hardware.
//
//   totem_synth_lab                 speed test: how much of one processor core 8 pads need
//   totem_synth_lab FOLDER          also writes WAV files of each instrument to FOLDER (struck, and
//                                   scraped), and of the room (a snare walking round the listener, on
//                                   headphones and speakers)
//   totem_synth_lab FILE.wav hihat SETTING VALUE ...
//                                   writes the hi-hat demo with its top cymbal's settings changed,
//                                   SETTING by number (param::body, param::cymbal), VALUE in its unit
//
// Run the speed test on the Raspberry Pi to see how much room there is for more.

#include "totem/engine/Denormals.h"
#include "totem/engine/Room.h"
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

// Hi-hat: closed eighth notes (the foot resting on the pedal), then open, half open, the pedal
// alone, an open note closed by letting the foot drop, and strikes from the bell to the edge.
Stereo hiHatDemo(const SynthPatch& patch) {
    auto program = compiled(patch);
    SynthProgram::RenderParams p;
    Stereo out;
    auto hit = [&](float velocity, double seconds) {
        program->strike(velocity);
        play(*program, p, out, seconds);
    };
    auto pedal = [&](float lift, double seconds) { // how far a finger lifts the foot, 0 = let go
        p.controls.pedalLift = lift;
        program->wake();
        play(*program, p, out, seconds);
    };
    p.controls.position = 0.7f;
    pedal(0.0f, 0.3);
    for (int i = 0; i < 8; ++i)
        hit(i % 2 == 0 ? 0.85f : 0.5f, 0.2);
    pedal(1.0f, 0.3);
    hit(0.8f, 1.5);
    for (float lift : {0.78f, 0.75f, 0.73f}) { // half open: sizzle
        pedal(lift, 0.2);
        hit(0.8f, 0.8);
    }
    pedal(1.0f, 0.5);
    for (int i = 0; i < 4; ++i) { // the pedal alone: pushed down, then lifted
        pedal(0.001f, 0.25);
        pedal(1.0f, 0.25);
    }
    for (int i = 0; i < 4; ++i) { // let go, and the foot drops
        pedal(0.0f, 0.25);
        pedal(1.0f, 0.25);
    }
    hit(0.9f, 0.4); // open, then closed by letting the foot drop
    pedal(0.0f, 0.9);
    p.controls.pedalLift = 0.0f;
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

// Crash: edge hits soft to hard; from the bell to the edge; a crash choked by pressing hard, then
// one dulled by a light touch; then a hard crash left to ring out, rocking on its stand.
Stereo crashDemo(const SynthPatch& patch) {
    auto program = compiled(patch);
    SynthProgram::RenderParams p;
    Stereo out;
    p.controls.position = 0.9f;
    for (float velocity : {0.2f, 0.4f, 0.6f, 0.8f, 1.0f}) {
        program->strike(velocity);
        play(*program, p, out, 1.5);
    }
    for (float position : {0.0f, 0.1f, 0.3f, 0.5f, 0.7f, 1.0f}) {
        p.controls.position = position;
        program->strike(0.7f);
        play(*program, p, out, 1.5);
    }
    p.controls.position = 0.9f;
    for (float press : {1.0f, 0.2f}) {
        program->strike(0.9f);
        play(*program, p, out, 0.6);
        p.controls.pressure = press;
        play(*program, p, out, 1.4);
        p.controls.pressure = 0.0f;
    }
    program->strike(1.0f);
    play(*program, p, out, 7.0);
    return out;
}

// Plays with the side motion (and pressure) following `side(t)`, updated every 64 samples as the
// hardware would send it.
template <class Side>
void shake(SynthProgram& program, SynthProgram::RenderParams& p, Stereo& out, double seconds, Side side) {
    const int blocks = static_cast<int>(seconds * kRate / kBufferFrames);
    for (int b = 0; b < blocks; ++b) {
        p.controls.side = std::clamp(static_cast<float>(side(b * kBufferFrames / static_cast<double>(kRate))), -1.0f, 1.0f);
        program.wake();
        play(program, p, out, static_cast<double>(kBufferFrames) / kRate);
    }
    p.controls.side = 0.0f;
}

// Tambourine: hits soft to hard; the middle to the rim; shaking gently to hard; shaking with the
// jingles held; then a groove: shaken in 16ths, struck on 2 and 4.
Stereo tambourineDemo(const SynthPatch& patch) {
    constexpr double kTwoPi = 6.283185307179586;
    auto program = compiled(patch);
    SynthProgram::RenderParams p;
    Stereo out;
    p.controls.position = 0.6f;
    for (float velocity : {0.2f, 0.4f, 0.6f, 0.8f, 1.0f}) {
        program->strike(velocity);
        play(*program, p, out, 0.6);
    }
    for (float position : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        p.controls.position = position;
        program->strike(0.8f);
        play(*program, p, out, 0.6);
    }
    for (double size : {0.2, 0.5, 1.0}) { // 5 shakes a second
        shake(*program, p, out, 1.6, [&](double t) { return size * std::sin(kTwoPi * 5.0 * t); });
        play(*program, p, out, 0.5);
    }
    for (float press : {0.4f, 1.0f}) {
        p.controls.pressure = press;
        shake(*program, p, out, 1.2, [](double t) { return std::sin(kTwoPi * 5.0 * t); });
        p.controls.pressure = 0.0f;
        play(*program, p, out, 0.4);
    }
    p.controls.position = 0.8f;
    for (int bar = 0; bar < 2; ++bar)
        for (int beat = 0; beat < 4; ++beat) { // 120 bpm
            if (beat % 2 == 1)
                program->strike(0.9f);
            shake(*program, p, out, 0.5, [](double t) { // a quick push each 16th, back and forth
                const double sixteenth = 0.125, u = std::fmod(t, 2.0 * sixteenth) / sixteenth;
                return u < 1.0 ? 0.8 * std::sin(0.5 * kTwoPi * u) : -0.8 * std::sin(0.5 * kTwoPi * (u - 1.0));
            });
        }
    play(*program, p, out, 1.0);
    return out;
}

// A finger dragged up the strip slowly, then faster and faster; swept back and forth as a brush;
// then dragged over the sound of a hit while it rings. A hi-hat: open, then closed.
Stereo scrapeDemo(const SynthPatch& patch) {
    auto program = compiled(patch);
    SynthProgram::RenderParams p;
    Stereo out;
    const bool hiHat = patch.findType(NodeType::Pedal) != nullptr;
    auto scraped = [&](double seconds, auto amountAt, auto positionAt) {
        const int blocks = static_cast<int>(seconds * kRate / kBufferFrames);
        for (int b = 0; b < blocks; ++b) {
            const double t = static_cast<double>(b) / blocks;
            p.controls.scrape = amountAt(t);
            p.controls.scrapePosition = positionAt(t);
            program->wake();
            play(*program, p, out, static_cast<double>(kBufferFrames) / kRate);
        }
        p.controls.scrape = 0.0f;
    };
    const std::vector<float> pedals = hiHat ? std::vector<float>{1.0f, 0.0f} : std::vector<float>{0.0f}; // open, closed
    for (const float pedal : pedals) {
        p.controls.pedalLift = pedal;
        // The same 80% of the strip, quicker each time (a scrape's amount follows the speed).
        const double times[] = {2.0, 1.0, 0.5, 0.3};
        const float amounts[] = {0.15f, 0.4f, 0.7f, 1.0f};
        for (int i = 0; i < 4; ++i) {
            scraped(times[i], [&](double) { return amounts[i]; }, [](double t) { return static_cast<float>(0.1 + 0.8 * t); });
            play(*program, p, out, 0.4);
        }
        // A brush: back and forth 1.5 times a second, fastest in the middle of each sweep.
        constexpr double kSweeps = 3.0 * 1.5;
        scraped(3.0, [](double t) { return static_cast<float>(0.15 + 0.75 * std::abs(std::cos(6.283185307 * kSweeps * t))); },
                [](double t) { return static_cast<float>(0.5 + 0.35 * std::sin(6.283185307 * kSweeps * t)); });
        play(*program, p, out, 0.6);
        // Struck, then scraped while it rings.
        p.controls.position = 0.3f;
        program->strike(0.7f);
        play(*program, p, out, 0.15);
        scraped(0.8, [](double) { return 0.6f; }, [](double t) { return static_cast<float>(0.3 + 0.5 * t); });
        play(*program, p, out, 1.0);
    }
    return out;
}

void speedTest(const SynthPatch& patch, bool scraping = false) {
    constexpr int kPads = 8;
    constexpr double kSeconds = 10.0;
    std::vector<std::unique_ptr<SynthProgram>> pads;
    for (int i = 0; i < kPads; ++i)
        pads.push_back(compiled(patch));
    std::vector<float> l(kBufferFrames), r(kBufferFrames);
    SynthProgram::RenderParams p;
    p.controls.pedalLift = patch.findType(NodeType::Pedal) != nullptr ? 0.3f : 0.0f; // pressed: the most work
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
            if (scraping) { // and dragged all the time, as fast as it goes
                p.controls.scrape = 1.0f;
                p.controls.scrapePosition = p.controls.position;
                pads[static_cast<std::size_t>(i)]->wake();
            }
            if (patch.findType(NodeType::Jingles) != nullptr) { // shaken all the time: the most work
                p.controls.side = static_cast<float>(std::sin(6.283185307 * 6.0 * b * kBufferFrames / kRate));
                pads[static_cast<std::size_t>(i)]->wake();
            }
            pads[static_cast<std::size_t>(i)]->render(p, l.data(), r.data(), kBufferFrames);
        }
        worst = std::max(worst, std::chrono::duration<double>(Clock::now() - t).count());
    }
    const double total = std::chrono::duration<double>(Clock::now() - start).count();
    std::printf("%-12s 8 pads: %5.2f%% of one core; slowest %d-frame buffer %5.1f%% of the time available\n",
                (patch.name + (scraping ? " scraped" : "")).c_str(), 100.0 * total / kSeconds, kBufferFrames,
                100.0 * worst * kRate / kBufferFrames);
}

// The room: 8 pads in it, all sounding all the time (the most work), with speakers and headphones.
void roomSpeedTest() {
    for (const bool headphones : {false, true}) {
        Room room;
        room.prepare(kRate);
        room.setParam(RoomParam::Headphones, headphones ? 1.0f : 0.0f);
        room.setParam(RoomParam::Bounce, 0.8f);
        for (int pad = 0; pad < kNumPads; ++pad) {
            room.setPadParam(pad, PadParam::InRoom, 1.0f);
            room.setPadParam(pad, PadParam::RoomX, -2.0f + 0.5f * static_cast<float>(pad));
            room.setPadParam(pad, PadParam::RoomY, 1.0f);
        }
        std::vector<float> l(kBufferFrames), r(kBufferFrames);
        const ScopedNoDenormals noDenormals;
        using Clock = std::chrono::steady_clock;
        constexpr double kSeconds = 10.0;
        const int buffers = static_cast<int>(kSeconds * kRate / kBufferFrames);
        std::uint32_t noise = 1;
        double worst = 0.0;
        const auto start = Clock::now();
        for (int b = 0; b < buffers; ++b) {
            const auto t = Clock::now();
            room.clear(kBufferFrames);
            for (int pad = 0; pad < kNumPads; ++pad) {
                float* bus = room.bus(pad);
                for (int i = 0; i < kBufferFrames; ++i) {
                    noise = noise * 1664525u + 1013904223u;
                    bus[i] = 0.1f * (static_cast<float>(noise >> 8) / 8388608.0f - 1.0f);
                }
            }
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            room.process(l.data(), r.data(), kBufferFrames);
            worst = std::max(worst, std::chrono::duration<double>(Clock::now() - t).count());
        }
        const double total = std::chrono::duration<double>(Clock::now() - start).count();
        std::printf("%-12s 8 pads: %5.2f%% of one core; slowest %d-frame buffer %5.1f%% of the time available\n",
                    headphones ? "Room (head)" : "Room (spkr)", 100.0 * total / kSeconds, kBufferFrames,
                    100.0 * worst * kRate / kBufferFrames);
    }
}

// A snare struck as it walks round the listener (in front, right, behind, left), then above, far
// off, and outside the walls.
Stereo roomDemo(bool headphones) {
    auto program = compiled(makeSnare());
    Room room;
    room.prepare(kRate);
    room.setParam(RoomParam::Headphones, headphones ? 1.0f : 0.0f);
    room.setParam(RoomParam::Width, 8.0f);
    room.setParam(RoomParam::Depth, 8.0f);
    room.setParam(RoomParam::ListenerY, 0.0f);
    room.setPadParam(0, PadParam::InRoom, 1.0f);
    SynthProgram::RenderParams p;
    p.room = true;
    p.controls.position = 0.4f;
    Stereo out;
    struct Spot {
        float x, y, z;
        bool outside;
    };
    const Spot spots[] = {{0, 2, 1.2f, false},  {1.4f, 1.4f, 1.2f, false}, {2, 0, 1.2f, false}, {1.4f, -1.4f, 1.2f, false},
                          {0, -2, 1.2f, false}, {-1.4f, -1.4f, 1.2f, false}, {-2, 0, 1.2f, false}, {-1.4f, 1.4f, 1.2f, false},
                          {0, 0.3f, 2.9f, false}, {0, 3.8f, 1.2f, false}, {6.0f, 0, 1.2f, true}};
    for (const Spot& spot : spots) {
        room.setParam(RoomParam::AllowOutside, spot.outside ? 1.0f : 0.0f);
        room.setPadParam(0, PadParam::RoomX, spot.x);
        room.setPadParam(0, PadParam::RoomY, spot.y);
        room.setPadParam(0, PadParam::RoomZ, spot.z);
        for (int hit = 0; hit < 2; ++hit) {
            program->strike(0.8f);
            const int frames = kRate * 45 / 100;
            const auto start = out.l.size();
            out.grow(frames);
            for (int done = 0; done < frames; done += kBufferFrames) {
                const int n = std::min(kBufferFrames, frames - done);
                room.clear(n);
                program->render(p, room.bus(0), room.bus(0), n);
                room.process(out.l.data() + start + done, out.r.data() + start + done, n);
            }
        }
    }
    return out;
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
    roomSpeedTest();
    if (argc > 1) {
        std::filesystem::create_directories(argv[1]);
        writeWav(std::filesystem::path(argv[1]) / "Room - headphones.wav", roomDemo(true));
        writeWav(std::filesystem::path(argv[1]) / "Room - speakers.wav", roomDemo(false));
    }
    for (const SynthPatch& patch : {makeHandDrum(), makeMarimba(), makeTablaDayan(), makeTablaBayan(), makeSnare(), makeRockKick(),
                                    makeJazzKick(), makeHiHat(), makeTambourine(), makeTambourineDouble(),
                                    makeTambourineHeadless(), makeTambourineHeadlessDouble(), makeThinCrash(),
                                    makeMediumCrash()}) {
        speedTest(patch);
        speedTest(patch, true);
        if (argc > 1) {
            std::filesystem::create_directories(argv[1]);
            const bool hiHat = patch.findType(NodeType::Pedal) != nullptr;
            const bool kick = std::count_if(patch.nodes.begin(), patch.nodes.end(),
                                            [](const PatchNode& n) { return n.type == NodeType::Head; }) == 2;
            const bool tambourine = patch.findType(NodeType::Jingles) != nullptr;
            const bool crash = patch.findType(NodeType::Swing) != nullptr;
            writeWav(std::filesystem::path(argv[1]) / (patch.name + ".wav"),
                     hiHat ? hiHatDemo(patch) : kick ? kickDemo(patch) : tambourine ? tambourineDemo(patch)
                     : crash ? crashDemo(patch) : demo(patch));
            writeWav(std::filesystem::path(argv[1]) / (patch.name + " - scraped.wav"), scrapeDemo(patch));
        }
    }
    return 0;
}
