// TotemDrum test app: runs the full drum machine on the desktop with a simulated front panel.
// The keyboard and mouse wheel act as the hardware buttons and jog wheel (see KeyboardMapper.h).
//
// Three windows:
//   - "Hardware": the drum machine's front panel, played with the mouse (see HardwarePanel.h)
//   - "Screen": its touch display, at first exactly over the display on the panel; it can be moved
//     and resized. Closing it puts the screen back on the panel; a click there brings it back.
//   - "Test App": temporary status and test controls

#include "FileButtons.h"
#include "HardwarePanel.h"
#include "InstrumentPanel.h"
#include "KeyboardMapper.h"

#include "totem/app/AppOptions.h"
#include "totem/app/ControlIds.h"
#include "totem/app/DrumMachine.h"
#include "totem/app/Memory.h"
#include "totem/app/NoteRepeat.h"
#include "totem/hal/SimControlSurface.h"

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED // keep our own main() (console app); we call SDL_SetMainReady()
#include <SDL3/SDL_main.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX // stop windows.h defining min/max macros, which break std::min/std::max
#endif
#include <windows.h>
#include <timeapi.h>
#endif

using namespace totem;

namespace {

constexpr Uint64 kFrameIntervalNs = 16'666'667; // ~60 fps redraw

const char* stateName(TransportState s) {
    switch (s) {
    case TransportState::Stopped: return "STOPPED";
    case TransportState::CountIn: return "COUNT-IN";
    case TransportState::Playing: return "PLAYING";
    }
    return "?";
}

ImU32 toImColor(hal::Rgb c) { return IM_COL32(c.r, c.g, c.b, 255); }

void drawLed(const char* label, hal::Rgb colour) {
    const float radius = ImGui::GetTextLineHeight() * 0.5f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool off = colour == hal::Rgb{};
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(pos.x + radius, pos.y + radius), radius,
                                                off ? IM_COL32(60, 60, 60, 255) : toImColor(colour));
    ImGui::Dummy(ImVec2(radius * 2.0f, radius * 2.0f));
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(0.0f, radius * 3.0f);
}

// Position within a sequence, for display (ignores speed changes made while playing).
double sequencePosition(const Sequence& s, double songPos) {
    const double L = songPos * std::clamp(s.speed, kMinSequenceSpeed, kMaxSequenceSpeed);
    const auto length = static_cast<double>(s.length);
    const double loopLength = static_cast<double>(std::max<std::int64_t>(1, s.loopEnd - s.loopStart));
    double from = 0.0, progress = L, to = length;
    if (L >= length) {
        from = static_cast<double>(s.loopStart);
        to = static_cast<double>(s.loopEnd);
        progress = std::fmod(L - length, loopLength);
    }
    return s.direction == PlayDirection::Reverse ? to - progress : from + progress;
}

// Temporary controls for the sequence being recorded, until the real sequence GUI exists.
void drawSequence(app::DrumMachine& machine, std::int64_t ticksPerBar) {
    const Song& song = machine.song();
    const Sequence* seq = song.findSequence(song.recordSequenceId);
    if (seq == nullptr)
        return;
    ImGui::SeparatorText("Sequence (recording into)");

    int notes = 0;
    for (const Track& t : seq->tracks)
        for (const Channel& c : t.channels)
            if (c.kind == ChannelKind::Gate)
                for (const Point& p : c.points)
                    notes += p.value > 0.0f ? 1 : 0;
    const auto pos = static_cast<std::int64_t>(sequencePosition(*seq, machine.songPosition()));
    ImGui::Text("%s   at %lld.%lld   %d notes   undo levels: %zu", seq->name.c_str(),
                static_cast<long long>(pos / ticksPerBar + 1), static_cast<long long>(pos % ticksPerBar / kInternalPpqn + 1),
                notes, machine.undoLevels());

    const std::uint32_t id = seq->id;
    auto edit = [&machine, id](auto&& change) {
        machine.editSong([&](Song& s) {
            if (Sequence* q = s.findSequence(id))
                change(*q);
        });
    };

    int bars[3] = {static_cast<int>(seq->length / ticksPerBar), static_cast<int>(seq->loopStart / ticksPerBar),
                   static_cast<int>(seq->loopEnd / ticksPerBar)};
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    if (ImGui::SliderInt3("Length / loop start / loop end (bars)", bars, 0, 16)) {
        bars[0] = std::max(1, bars[0]);
        bars[1] = std::clamp(bars[1], 0, bars[0] - 1);
        bars[2] = std::clamp(bars[2], bars[1] + 1, bars[0]);
        edit([&](Sequence& q) {
            q.length = bars[0] * ticksPerBar;
            q.loopStart = bars[1] * ticksPerBar;
            q.loopEnd = bars[2] * ticksPerBar;
        });
    }
    float speed = static_cast<float>(seq->speed);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    if (ImGui::SliderFloat("Speed", &speed, 0.25f, 4.0f, "%.2fx", ImGuiSliderFlags_Logarithmic))
        edit([&](Sequence& q) { q.speed = speed; });
    bool reverse = seq->direction == PlayDirection::Reverse;
    if (ImGui::Checkbox("Reverse", &reverse))
        edit([&](Sequence& q) { q.direction = reverse ? PlayDirection::Reverse : PlayDirection::Forward; });
    ImGui::SameLine();
    bool active = seq->active;
    if (ImGui::Checkbox("Active", &active))
        edit([&](Sequence& q) { q.active = active; });
    ImGui::SameLine();
    if (ImGui::Button("Clear notes"))
        edit([](Sequence& q) { q.tracks.clear(); });
}

// What the drum machine is receiving from the touch pads.
void drawTouchPads(const app::DrumMachine& machine) {
    ImGui::SeparatorText("Touch pads (play them in the Hardware window)");
    if (!ImGui::BeginTable("touch pads", 7, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
        return;
    for (const char* heading : {"Pad", "Mode", "Velocity", "Pressure", "Side", "Repeat", "Touches (position / size)"})
        ImGui::TableSetupColumn(heading);
    ImGui::TableHeadersRow();
    for (int i = 0; i < hal::kNumTouchPads; ++i) {
        const app::TouchPadState& pad = machine.touchPad(i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const Sample* sample = machine.padSample(i);
        ImGui::Text("%s%s", sample != nullptr ? sample->name.c_str() : "(empty)", pad.held ? " *" : "");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(pad.mode == app::PadMode::Sequencer ? "Sequencer" : "Free play");
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", pad.velocity);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", pad.pressure);
        ImGui::TableNextColumn();
        ImGui::Text("%+.2f", pad.side);
        ImGui::TableNextColumn();
        if (pad.repeatTicks > 0)
            ImGui::Text("1/%d", 4 * kInternalPpqn / pad.repeatTicks);
        ImGui::TableNextColumn();
        for (const auto& touch : pad.touches) {
            if (!touch.down)
                continue;
            ImGui::Text("%.3f / %.2f ", touch.position, touch.size);
            ImGui::SameLine();
        }
    }
    ImGui::EndTable();
}

// The song: Load, Save and Save As, into the internal memory (see Memory.h).
void drawSong(app::DrumMachine& machine, app::Memory& memory, testapp::FileButtons& buttons) {
    ImGui::SeparatorText("Song");
    ImGui::Text("%s", memory.songName().empty() ? "(no song)" : memory.songName().c_str());
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 2.0f);
    std::string error;
    if (auto name = buttons.load("Load", [&memory] {
            auto names = memory.songs();
            names.insert(names.begin(), app::Memory::kDefaultSong);
            return names;
        })) {
        const bool ok = memory.loadSong(machine, *name, error);
        buttons.report(ok, "Loaded " + memory.songName(), error);
    }
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        const bool ok = memory.saveSong(machine, error);
        buttons.report(ok, "Saved " + memory.songName(), error);
    }
    ImGui::SameLine();
    if (auto name = buttons.saveAs("Save As", memory.songName(), [&memory](const std::string& n) { return memory.songExists(n); })) {
        const bool ok = memory.saveSongAs(machine, *name, error);
        buttons.report(ok, "Saved as " + memory.songName(), error);
    }
    ImGui::TextDisabled("The song is its 8 instruments and the room. Nothing is written until you save;\n"
                        "saving the default song changes what loads at start.");
    buttons.drawMessage();
}

// Temporary status / test panel.
// The Main tab: settings for the whole machine. The song, the room the pads are heard in, where
// the listener and the origin point are, and how it is heard.
struct MainTab {
    testapp::FileButtons song;
    testapp::FileButtons room;
};

void drawMain(app::DrumMachine& machine, app::Memory& memory, MainTab& tab, hal::SimControlSurface& surface) {
    // The volume knob on the panel: sent as the knob would, through the control surface.
    ImGui::SeparatorText("Volume");
    float knob = machine.volume();
    char level[32];
    const float gain = app::volumeGain(knob);
    if (gain > 0.0f)
        std::snprintf(level, sizeof(level), "%.0f%%%%  (%.1f dB)", knob * 100.0f, 20.0f * std::log10(gain));
    else
        std::snprintf(level, sizeof(level), "0%%%%  (silent)");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (ImGui::SliderFloat("Main volume (the volume knob)", &knob, 0.0f, 1.0f, level))
        surface.inject({hal::ControlType::Knob, app::ids::kKnobVolume, knob});

    drawSong(machine, memory, tab.song);

    const RoomSettings& room = machine.roomSettings();
    const float width = ImGui::GetFontSize() * 14.0f;
    auto slider = [&](RoomParam param, const char* format) {
        const RoomParamRange range = roomParamRange(param);
        float value = roomParamValue(room, param);
        ImGui::SetNextItemWidth(width);
        if (ImGui::SliderFloat(roomParamName(param), &value, range.min, range.max, format))
            machine.setRoomParam(param, value);
    };

    ImGui::SeparatorText("Room");
    ImGui::Text("%s", memory.roomName().empty() ? "(room)" : memory.roomName().c_str());
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 2.0f);
    std::string error;
    if (auto name = tab.room.load("Load room", [&memory] { return memory.roomPresets(); })) {
        const bool ok = memory.loadRoom(machine, *name, error);
        tab.room.report(ok, "Loaded the room " + memory.roomName(), error);
    }
    ImGui::SameLine();
    if (auto name = tab.room.saveAs("Save room as", memory.roomName(), [&memory](const std::string& n) { return memory.roomExists(n); })) {
        const bool ok = memory.saveRoomAs(machine, *name, error);
        tab.room.report(ok, "Saved the room as " + memory.roomName(), error);
    }
    tab.room.drawMessage();
    slider(RoomParam::Width, "%.1f m");
    slider(RoomParam::Depth, "%.1f m");
    slider(RoomParam::Height, "%.1f m");
    slider(RoomParam::Bounce, "%.2f");
    ImGui::SameLine();
    ImGui::TextDisabled("(dead .. very live walls)");
    slider(RoomParam::Tone, "%.2f");
    ImGui::SameLine();
    ImGui::TextDisabled("(soft, dark .. hard, bright walls)");
    ImGui::Text("Echo dies away in %.2f s", room::decaySeconds(room));

    ImGui::SeparatorText("Listener (from the origin)");
    slider(RoomParam::ListenerX, "%+.2f m");
    slider(RoomParam::ListenerY, "%+.2f m");
    slider(RoomParam::ListenerZ, "%+.2f m");
    slider(RoomParam::Facing, "%+.0f deg");
    ImGui::SameLine();
    ImGui::TextDisabled("(0 = facing the front wall)");

    ImGui::SeparatorText("Origin (from the middle of the floor)");
    ImGui::TextDisabled("The listener and every pad stand relative to it: moving it moves them all.");
    slider(RoomParam::OriginX, "%+.2f m");
    slider(RoomParam::OriginY, "%+.2f m");
    slider(RoomParam::OriginZ, "%+.2f m");
    if (ImGui::Button("Back to the middle of the floor")) {
        machine.setRoomParam(RoomParam::OriginX, 0.0f);
        machine.setRoomParam(RoomParam::OriginY, 0.0f);
        machine.setRoomParam(RoomParam::OriginZ, 0.0f);
    }
    bool outside = room.allowOutside;
    if (ImGui::Checkbox("Allow outside (off: points outside the walls are kept just inside)", &outside))
        machine.setRoomParam(RoomParam::AllowOutside, outside ? 1.0f : 0.0f);

    ImGui::SeparatorText("Listening");
    static constexpr const char* kNames[] = {"Automatic (follows the output)", "Headphones", "Speakers"};
    int listening = static_cast<int>(machine.listening());
    ImGui::SetNextItemWidth(width);
    if (ImGui::Combo("Heard with", &listening, kNames, 3))
        machine.setListening(static_cast<app::Listening>(listening));
    ImGui::TextDisabled(room.headphones ? "Now: headphones, through a modelled head (3D: front, back, above)"
                                        : "Now: speakers, panned left to right");

    ImGui::SeparatorText("Metronome");
    bool metronome = machine.metronomeInPlayback();
    if (ImGui::Checkbox("Metronome during playback (always on when recording)", &metronome))
        machine.setMetronomeInPlayback(metronome);
}

void drawPanel(app::DrumMachine& machine, app::Memory& memory, MainTab& mainTab, hal::SimControlSurface& surface,
               int countInBeat, testapp::InstrumentPanel& instruments) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("Test panel", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);

    // Transport
    const TransportState state = machine.transportState();
    const std::int64_t tick = machine.songTick();
    const int bpb = machine.engine().beatsPerBar();
    const std::int64_t ticksPerBar = static_cast<std::int64_t>(kInternalPpqn) * bpb;
    ImGui::SeparatorText("Transport");
    if (state == TransportState::CountIn)
        ImGui::Text("%s %d/%d", stateName(state), countInBeat + 1, bpb);
    else
        ImGui::TextUnformatted(stateName(state));
    ImGui::SameLine(0.0f, 30.0f);
    if (machine.isRecording())
        ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), state == TransportState::Stopped ? "REC ARMED" : "REC");
    else
        ImGui::TextDisabled("rec off");
    ImGui::Text("Position %lld.%lld.%02lld   Tempo %.0f BPM", static_cast<long long>(tick / ticksPerBar + 1),
                static_cast<long long>(tick % ticksPerBar / kInternalPpqn + 1),
                static_cast<long long>(tick % kInternalPpqn), machine.tempo());

    if (!ImGui::BeginTabBar("tabs")) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabItem("Main")) {
        drawMain(machine, memory, mainTab, surface);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Sounds")) {
        ImGui::Text("Mode: %s     F1 (Num 1) note repeat: %s", app::functionModeName(machine.functionMode()),
                    machine.noteRepeat() ? "ON" : "off");
        instruments.draw(machine, memory);
        ImGui::EndTabItem();
    }
    if (!ImGui::BeginTabItem("Status")) {
        ImGui::EndTabBar();
        ImGui::End();
        return;
    }
    drawSequence(machine, ticksPerBar);

    // LEDs as the hardware would show them
    ImGui::SeparatorText("Panel LEDs");
    drawLed("Beat", surface.led(app::ids::kLedBeat));
    drawLed("Play", surface.led(app::ids::kLedPlay));
    drawLed("Record", surface.led(app::ids::kLedRecord));
    ImGui::NewLine();

    drawTouchPads(machine);

    // Help + diagnostics
    ImGui::SeparatorText("Keys");
    ImGui::TextUnformatted("Space: play from start    Left Alt: pause/resume (hold 1 s: stop all sounds)\n"
                           "Right Ctrl: record on/off    Right Alt: undo    Mouse wheel: jog (Shift = x10)\n"
                           "Touch pads: Q A Z / W S X / ... / I K , (top, middle, bottom)    Pad buttons: 1 - 8\n"
                           "Numpad 1 - 5: F1 - F5    F1: note repeat on/off    F3 (hold) + touch strip: pad pitch\n"
                           "F2: pad control on/off    F4: edit on/off (pad button: the pad; click the tabs on the screen: its pages)    F5: sequence");
    ImGui::SeparatorText("Audio");
    const auto& audio = machine.audioDevice();
    ImGui::Text("%s / %s, %.0f Hz, %u frames (%.2f ms)", audio.apiName().c_str(), audio.deviceName().c_str(),
                audio.sampleRate(), audio.bufferFrames(), 1000.0 * audio.bufferFrames() / audio.sampleRate());
    if (audio.automatic())
        ImGui::TextDisabled("Output chosen automatically: headphones when plugged in, else the TV (HDMI), else the default");
    ImGui::Text("Voices %d   Underruns %llu", machine.engine().activeVoiceCount(),
                static_cast<unsigned long long>(audio.underruns()));

    ImGui::EndTabItem();
    ImGui::EndTabBar();
    ImGui::End();
}

// A desktop window with its own ImGui context (ImGui keeps all its state in a context).
struct GuiWindow {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    ImGuiContext* context = nullptr;

    bool create(const char* title, int width, int height, float scale) {
        window = SDL_CreateWindow(title, width, height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        renderer = window ? SDL_CreateRenderer(window, nullptr) : nullptr;
        if (renderer == nullptr)
            return false;
        context = ImGui::CreateContext();
        ImGui::SetCurrentContext(context); // CreateContext() keeps the previous one current
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::StyleColorsDark();
        ImGui::GetStyle().ScaleAllSizes(scale);
        ImGui::GetStyle().FontScaleDpi = scale;
        ImGui_ImplSDLRenderer3_Init(renderer);
        return true;
    }

    // Draws whatever was added since ImGui::NewFrame().
    void present() {
        ImGui::Render();
        const ImGuiIO& io = ImGui::GetIO();
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer, 20, 20, 24, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    void destroy() {
        ImGui::SetCurrentContext(context);
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui::DestroyContext(context);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
    }
};

// Puts the two windows next to each other if the screen is wide enough.
void arrangeWindows(SDL_Window* left, SDL_Window* right) {
    SDL_Rect area{};
    int top = 0, frame = 0, leftWidth = 0, rightWidth = 0;
    if (!SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &area))
        return;
    SDL_GetWindowBordersSize(left, &top, &frame, nullptr, nullptr);
    SDL_GetWindowSize(left, &leftWidth, nullptr);
    SDL_GetWindowSize(right, &rightWidth, nullptr);
    const int spare = area.w - leftWidth - rightWidth - 4 * frame;
    const int gap = std::max(0, spare / 3);
    SDL_SetWindowPosition(left, area.x + frame + gap, area.y + top);
    SDL_SetWindowPosition(right, area.x + area.w - rightWidth - frame - gap, area.y + top);
}

// Puts the screen window exactly over the display drawn on the hardware panel.
void placeScreenWindow(SDL_Window* screen, SDL_Window* hardware, testapp::HardwarePanel& panel) {
    SDL_SyncWindow(hardware); // its position may still be on its way
    int x = 0, y = 0, width = 0, height = 0;
    SDL_GetWindowPosition(hardware, &x, &y);
    SDL_GetWindowSize(hardware, &width, &height);
    panel.setWindowSize(static_cast<float>(width), static_cast<float>(height));
    const ImVec4 display = panel.displayRect();
    SDL_SetWindowSize(screen, static_cast<int>(std::lround(display.z)), static_cast<int>(std::lround(display.w)));
    SDL_SetWindowPosition(screen, x + static_cast<int>(std::lround(display.x)), y + static_cast<int>(std::lround(display.y)));
}

// Where the touch display is in the screen window: as large as fits, keeping its 800 x 480 shape.
// Returns its top left corner, and its scale in window pixels per screen pixel.
ImVec2 screenWindowPlace(SDL_Window* window, float& scale) {
    int width = 0, height = 0;
    SDL_GetWindowSize(window, &width, &height);
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    scale = std::min(w / static_cast<float>(app::kScreenWidth), h / static_cast<float>(app::kScreenHeight));
    return {(w - scale * static_cast<float>(app::kScreenWidth)) / 2.0f, (h - scale * static_cast<float>(app::kScreenHeight)) / 2.0f};
}

// A point in the screen window, in screen pixels.
ImVec2 screenWindowPoint(SDL_Window* window, float x, float y) {
    float scale = 1.0f;
    const ImVec2 corner = screenWindowPlace(window, scale);
    return {(x - corner.x) / scale, (y - corner.y) / scale};
}

// The touch display, as large as fits in the screen window, keeping its 800 x 480 shape.
void drawScreenWindow(SDL_Window* window, const testapp::HardwarePanel& panel, const app::DrumMachine& machine) {
    ImGuiIO& io = ImGui::GetIO();
    int width = 0, height = 0;
    SDL_GetWindowSize(window, &width, &height);
    const float density = SDL_GetWindowPixelDensity(window);
    io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    io.DisplayFramebufferScale = ImVec2(density, density);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::NewFrame();
    ImDrawList& out = *ImGui::GetBackgroundDrawList();
    out.AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, IM_COL32(0, 0, 0, 255));
    float scale = 1.0f;
    const ImVec2 origin = screenWindowPlace(window, scale);
    const ImVec2 size{scale * static_cast<float>(app::kScreenWidth), scale * static_cast<float>(app::kScreenHeight)};
    panel.drawScreen(out, machine, origin, ImVec2(origin.x + size.x, origin.y + size.y));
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
    timeBeginPeriod(1); // 1 ms wait granularity for the input loop
#endif

    // --- Drum machine ---
    hal::SimControlSurface surface;
    app::DrumMachine machine(surface);
    if (!machine.startAudio(options.audio, error)) {
        std::fprintf(stderr, "Audio: %s\n", error.c_str());
        return 1;
    }
    const auto& audio = machine.audioDevice();
    std::printf("Audio: %s / %s, %.0f Hz, %u frames per buffer, reported latency %.2f ms\n",
                audio.apiName().c_str(), audio.deviceName().c_str(), audio.sampleRate(), audio.bufferFrames(),
                audio.latencyMs());
    if (options.midiPort) {
        if (machine.openMidiInput(*options.midiPort, error))
            std::printf("MIDI in: %s\n", machine.midiInput().portName().c_str());
        else
            std::printf("MIDI in: %s\n", error.c_str());
    }
    app::Memory memory(options.memoryFolder.value_or(app::projectMemoryFolder()), app::factorySampleFolder());
    app::startSong(machine, memory, options);

    int countInBeat = 0;
    machine.setEventListener([&](const EngineEvent& e) {
        if (e.type == EventType::CountInBeat)
            countInBeat = static_cast<int>(e.position);
    });

    // --- Window ---
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_WINDOWS_ENABLE_MENU_MNEMONICS, "0"); // Alt must not open the system menu
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1"); // the click that switches window also counts
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    SDL_Rect screen{0, 0, 1920, 1080};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &screen);
    const int maxHeight = screen.h * 9 / 10; // leave room for the title bar

    // Hardware panel: 3 pixels per millimetre, if that fits the screen.
    const float perMm = std::min(3.0f * scale, static_cast<float>(maxHeight) / testapp::HardwarePanel::kHeight);

    IMGUI_CHECKVERSION();
    GuiWindow hardwareWindow;
    GuiWindow screenWindow;
    GuiWindow testWindow;
    if (!hardwareWindow.create("TotemDrum - Hardware", static_cast<int>(testapp::HardwarePanel::kWidth * perMm),
                               static_cast<int>(testapp::HardwarePanel::kHeight * perMm), scale) ||
        !testWindow.create("TotemDrum - Test App", static_cast<int>(820 * scale),
                           std::min(static_cast<int>(820 * scale), maxHeight), scale)) {
        std::fprintf(stderr, "SDL window/renderer: %s\n", SDL_GetError());
        return 1;
    }
    arrangeWindows(hardwareWindow.window, testWindow.window);
    testapp::HardwarePanel hardware(surface);
    // The screen window: on top of the hardware window (which owns it), over its display.
    if (!screenWindow.create("TotemDrum - Screen", 400, 240, scale)) {
        std::fprintf(stderr, "SDL window/renderer: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowParent(screenWindow.window, hardwareWindow.window);
    placeScreenWindow(screenWindow.window, hardwareWindow.window, hardware);
    hardware.setScreenInOwnWindow(true);
    bool screenShown = true;

    // ImGui handles the mouse in the test window only; HardwarePanel reads SDL's events itself.
    ImGui::SetCurrentContext(testWindow.context);
    ImGui_ImplSDL3_InitForSDLRenderer(testWindow.window, testWindow.renderer);
    // Let SDL keep sending mouse events while dragging outside a window. ImGui's own version of
    // this would cancel drags in the hardware window.
    ImGui_ImplSDL3_SetMouseCaptureMode(ImGui_ImplSDL3_MouseCaptureMode_Disabled);
    SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "1");

    testapp::KeyboardMapper keyboard(surface);
    testapp::InstrumentPanel instruments;
    MainTab mainTab;

    // --- Loop ---
    // Input is handled as soon as it arrives (waiting at most 1 ms) and passed straight to the
    // engine; the screen is redrawn at ~60 fps without vsync so drawing never delays input.
    bool running = true;
    Uint64 nextFrame = 0;
    while (running) {
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, 1)) {
            do {
                ImGui_ImplSDL3_ProcessEvent(&event);
                // Typing into a slider of the test window must not play the pads.
                ImGui::SetCurrentContext(testWindow.context);
                if (!ImGui::GetIO().WantTextInput && !hardware.handleKey(event))
                    keyboard.handle(event);
                if (SDL_GetWindowFromEvent(&event) == hardwareWindow.window)
                    hardware.handle(event);
                if (SDL_GetWindowFromEvent(&event) == screenWindow.window && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                    event.button.button == SDL_BUTTON_LEFT) {
                    const ImVec2 at = screenWindowPoint(screenWindow.window, event.button.x, event.button.y);
                    machine.touchScreen(at.x, at.y);
                }
                if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && SDL_GetWindowFromEvent(&event) == screenWindow.window) {
                    SDL_HideWindow(screenWindow.window); // the screen goes back on the panel
                    hardware.setScreenInOwnWindow(false);
                    screenShown = false;
                } else if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                    running = false;
                }
            } while (SDL_PollEvent(&event));
        }

        // A click on the display on the panel touches the screen; one on nothing brings its window back.
        if (const auto touch = hardware.takeScreenTouch(); touch && !machine.touchScreen(touch->x, touch->y)) {
            placeScreenWindow(screenWindow.window, hardwareWindow.window, hardware);
            SDL_ShowWindow(screenWindow.window);
            hardware.setScreenInOwnWindow(true);
            screenShown = true;
        }

        const Uint64 now = SDL_GetTicksNS();
        hardware.update(now);
        machine.update();

        if (now < nextFrame)
            continue;
        nextFrame = now + kFrameIntervalNs;

        // Hardware window
        ImGui::SetCurrentContext(hardwareWindow.context);
        ImGuiIO& io = ImGui::GetIO();
        int width = 0, height = 0;
        SDL_GetWindowSize(hardwareWindow.window, &width, &height);
        const float density = SDL_GetWindowPixelDensity(hardwareWindow.window);
        io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
        io.DisplayFramebufferScale = ImVec2(density, density);
        hardware.setWindowSize(io.DisplaySize.x, io.DisplaySize.y);
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui::NewFrame();
        hardware.draw(*ImGui::GetBackgroundDrawList(), machine);
        hardwareWindow.present();

        // Screen window
        if (screenShown) {
            ImGui::SetCurrentContext(screenWindow.context);
            drawScreenWindow(screenWindow.window, hardware, machine);
            screenWindow.present();
        }

        // Test window
        ImGui::SetCurrentContext(testWindow.context);
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        drawPanel(machine, memory, mainTab, surface, countInBeat, instruments);
        for (int pad = 0; pad < kNumPads; ++pad)
            hardware.setVelocity(pad, instruments.clickVelocity(pad));
        testWindow.present();
    }

    ImGui::SetCurrentContext(testWindow.context);
    ImGui_ImplSDL3_Shutdown();
    testWindow.destroy();
    screenWindow.destroy();
    hardwareWindow.destroy();
    SDL_Quit();

#if defined(_WIN32)
    timeEndPeriod(1);
#endif
    return 0;
}
