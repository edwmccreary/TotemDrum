#include "InstrumentPanel.h"

#include "totem/app/PadParameters.h"
#include "totem/app/Scales.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace totem::testapp {

namespace {

constexpr float kMajorScale[kNumPads] = {0.0f, 2.0f, 4.0f, 5.0f, 7.0f, 9.0f, 11.0f, 12.0f};

void useInstrument(app::DrumMachine& machine, int pad, const SynthPatch& patch, float pitch) {
    std::string error;
    machine.setPadPatch(pad, patch, error);
    machine.setPadPitch(pad, pitch);
}

bool settingSlider(const ParamInfo& info, float& normalised) {
    if (info.whole) { // a count: whole steps only
        int count = static_cast<int>(info.toValue(normalised));
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
        if (!ImGui::SliderInt(info.name, &count, static_cast<int>(info.min), static_cast<int>(info.max)))
            return false;
        normalised = info.toNormalised(static_cast<float>(count));
        return true;
    }
    float value = info.toValue(normalised);
    char format[32];
    std::snprintf(format, sizeof(format), "%%.%df %s", info.max >= 1000.0f ? 0 : info.max > 20.0f ? 1 : 2, info.unit);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (!ImGui::SliderFloat(info.name, &value, info.min, info.max, format,
                            info.logarithmic ? ImGuiSliderFlags_Logarithmic : ImGuiSliderFlags_None))
        return false;
    normalised = info.toNormalised(value);
    return true;
}

// A pad's effects (Effects.h): each with its place (before or after the room), on/off, order and
// settings. Settings are heard at once; the rest makes the effects anew (what rings in them stops).
void drawEffects(app::DrumMachine& machine, int pad) {
    ImGui::SeparatorText("Effects");
    const bool dry = !machine.padSettings(pad).inRoom;
    PadEffects effects = machine.padEffects(pad);
    bool changed = false;
    int count = 0;
    for (const EffectSettings& e : effects)
        count += e.type != EffectType::None ? 1 : 0;
    if (count == 0)
        ImGui::TextDisabled("No effects on this pad.");
    else if (dry)
        ImGui::TextDisabled("This pad is dry (not in the room): before and after the room are the same.");

    const float width = ImGui::GetFontSize() * 14.0f;
    for (int s = 0; s < kEffectSlots; ++s) {
        EffectSettings& e = effects[static_cast<std::size_t>(s)];
        if (e.type == EffectType::None)
            continue;
        const EffectInfo& info = effectInfo(e.type);
        ImGui::PushID(s);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%d. %s", s + 1, info.name);
        ImGui::SameLine(ImGui::GetFontSize() * 6.0f);
        changed |= ImGui::Checkbox("On", &e.on);
        ImGui::SameLine();
        int place = static_cast<int>(e.place);
        changed |= ImGui::RadioButton("Before the room", &place, static_cast<int>(EffectPlace::BeforeRoom));
        ImGui::SameLine();
        changed |= ImGui::RadioButton("After the room", &place, static_cast<int>(EffectPlace::AfterRoom));
        e.place = static_cast<EffectPlace>(place);
        ImGui::SameLine();
        if (ImGui::SmallButton("Up") && s > 0) {
            std::swap(effects[static_cast<std::size_t>(s)], effects[static_cast<std::size_t>(s - 1)]);
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Down") && s + 1 < count) {
            std::swap(effects[static_cast<std::size_t>(s)], effects[static_cast<std::size_t>(s + 1)]);
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) {
            e = EffectSettings{};
            changed = true;
        }
        if (changed) {
            ImGui::PopID();
            break; // the slots moved: draw them again next frame
        }

        const bool synced = e.type == EffectType::Delay && e.params[delay::Sync] >= 0.5f;
        ImGui::Indent();
        for (std::size_t p = 0; p < info.params.size(); ++p) {
            const EffectParamInfo& param = info.params[p];
            if (e.type == EffectType::Delay && ((p == delay::Time && synced) || (p == delay::Note && !synced)))
                continue; // the one that isn't used
            float value = e.params[p];
            bool moved = false;
            if (param.choices.size() == 2 && std::string(param.choices[0]) == "Off") {
                bool on = value >= 0.5f;
                const char* label = e.type == EffectType::Delay && p == delay::Sync ? "Sync to the tempo" : param.name;
                moved = ImGui::Checkbox(label, &on);
                value = on ? 1.0f : 0.0f;
            } else if (!param.choices.empty()) {
                int choice = static_cast<int>(value);
                ImGui::SetNextItemWidth(width);
                moved = ImGui::Combo(param.name, &choice, param.choices.data(), static_cast<int>(param.choices.size()));
                value = static_cast<float>(choice);
            } else {
                char format[32];
                std::snprintf(format, sizeof(format), "%%.%df %s", param.max >= 1000.0f ? 0 : param.max > 20.0f ? 1 : 2,
                              param.unit);
                ImGui::SetNextItemWidth(width);
                moved = ImGui::SliderFloat(param.name, &value, param.min, param.max, format,
                                           param.logarithmic ? ImGuiSliderFlags_Logarithmic : ImGuiSliderFlags_None);
            }
            if (moved)
                machine.setPadEffectParam(pad, s, static_cast<int>(p), value);
        }
        ImGui::Unindent();
        ImGui::PopID();
    }

    if (count < kEffectSlots) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Add");
        for (int t = 1; t < static_cast<int>(EffectType::Count); ++t) {
            const auto type = static_cast<EffectType>(t);
            ImGui::SameLine();
            if (ImGui::Button(effectInfo(type).name)) {
                effects[static_cast<std::size_t>(count)] = makeEffect(type);
                changed = true;
            }
        }
    }
    if (changed) {
        // Used slots first, in order.
        std::stable_partition(effects.begin(), effects.end(), [](const EffectSettings& e) { return e.type != EffectType::None; });
        machine.setPadEffects(pad, effects);
    }
}

// Pad control mode (F2): the scale and root note, and which setting the pads play with.
void drawPadControl(app::DrumMachine& machine) {
    ImGui::SeparatorText("Pad control (F2)");
    const float width = ImGui::GetFontSize() * 10.0f;
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("Scale", app::kScales[machine.padControlScale()].name)) {
        for (int i = 0; i < app::kNumScales; ++i)
            if (ImGui::Selectable(app::kScales[i].name, i == machine.padControlScale()))
                machine.setPadControlScale(i);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(width * 0.6f);
    if (ImGui::BeginCombo("Root note", app::noteName(machine.padControlRoot()).c_str())) {
        for (int root = app::kLowestRoot; root <= app::kHighestRoot; ++root)
            if (ImGui::Selectable(app::noteName(root).c_str(), root == machine.padControlRoot()))
                machine.setPadControlRoot(root);
        ImGui::EndCombo();
    }

    const int pad = machine.controlledPad();
    if (pad < 0) {
        ImGui::TextDisabled("Setting: choose a pad first (F2, then a pad button)");
        return;
    }
    auto oneLine = [](std::string name) {
        std::replace(name.begin(), name.end(), '\n', ' ');
        return name;
    };
    const LevelTarget& current = machine.padControlParameter(pad);
    const auto parameters = app::allParameters(machine.padPatch(pad));
    std::string currentName = "Pitch";
    for (const auto& p : parameters)
        if (p.target == current)
            currentName = oneLine(p.name);
    char label[32];
    std::snprintf(label, sizeof(label), "Setting of pad %d", pad + 1);
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(label, currentName.c_str())) {
        if (ImGui::Selectable("Pitch", current.kind == LevelTarget::Kind::None))
            machine.setPadControlParameter(pad, {});
        for (const auto& p : parameters)
            if (!(p.target.kind == LevelTarget::Kind::Pad && p.target.padParam == PadParam::Tune) &&
                ImGui::Selectable(oneLine(p.name).c_str(), p.target == current))
                machine.setPadControlParameter(pad, p.target);
        ImGui::EndCombo();
    }
}

} // namespace

void InstrumentPanel::draw(app::DrumMachine& machine, app::Memory& memory) {
    drawPadControl(machine);

    ImGui::SeparatorText("Pad sounds");
    if (ImGui::Button("All samples"))
        for (int i = 0; i < kNumPads; ++i) {
            machine.clearPadPatch(i);
            machine.setPadPitch(i, 0.0f);
        }
    ImGui::SameLine();
    if (ImGui::Button("All hand drums"))
        for (int i = 0; i < kNumPads; ++i)
            useInstrument(machine, i, makeHandDrum(), static_cast<float>(i));
    ImGui::SameLine();
    if (ImGui::Button("All marimba (C major)"))
        for (int i = 0; i < kNumPads; ++i)
            useInstrument(machine, i, makeMarimba(), kMajorScale[i]);
    ImGui::SameLine();
    if (ImGui::Button("Tabla + snare")) { // pads 1-2 bayan, 3-6 dayan, 7-8 snare
        for (int i = 0; i < 2; ++i)
            useInstrument(machine, i, makeTablaBayan(), 0.0f);
        for (int i = 2; i < 6; ++i)
            useInstrument(machine, i, makeTablaDayan(), 0.0f);
        useInstrument(machine, 6, makeSnare(), 0.0f);
        useInstrument(machine, 7, makeSnare(), -3.0f);
    }
    ImGui::SameLine();
    if (ImGui::Button("Hi-hats on 7-8")) { // the lowest third of the strip is the pedal
        useInstrument(machine, 6, makeHiHat(), 0.0f);
        useInstrument(machine, 7, makeHiHat(), 2.0f);
    }
    ImGui::SameLine();
    if (ImGui::Button("Kicks on 1-2")) { // pad 1 rock, pad 2 jazz
        useInstrument(machine, 0, makeRockKick(), 0.0f);
        useInstrument(machine, 1, makeJazzKick(), 0.0f);
    }
    ImGui::SameLine();
    if (ImGui::Button("Crashes on 3-4")) { // pad 3 thin 16", pad 4 medium 18"
        useInstrument(machine, 2, makeThinCrash(), 0.0f);
        useInstrument(machine, 3, makeMediumCrash(), 0.0f);
    }
    ImGui::SameLine();
    if (ImGui::Button("Tambourines on 5-8")) { // Shift + drag a pad sideways to shake it
        useInstrument(machine, 4, makeTambourine(), 0.0f);
        useInstrument(machine, 5, makeTambourineDouble(), 0.0f);
        useInstrument(machine, 6, makeTambourineHeadless(), 0.0f);
        useInstrument(machine, 7, makeTambourineHeadlessDouble(), 0.0f);
    }

    for (int i = 0; i < kNumPads; ++i) {
        char label[8];
        std::snprintf(label, sizeof(label), "%d", i + 1);
        if (i > 0)
            ImGui::SameLine();
        ImGui::RadioButton(label, &pad_, i);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(" <- pad to edit");

    const SynthPatch* current = machine.padPatch(pad_);
    const Sample* sample = machine.padSample(pad_);
    const std::string sampleName = sample != nullptr ? "Sample: " + sample->name : "Sample: (empty)";
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (ImGui::BeginCombo("Sound", current != nullptr ? current->name.c_str() : sampleName.c_str())) {
        if (ImGui::Selectable(sampleName.c_str(), current == nullptr)) {
            machine.clearPadPatch(pad_);
            machine.setPadPitch(pad_, 0.0f);
        }
        if (ImGui::Selectable("Hand Drum"))
            useInstrument(machine, pad_, makeHandDrum(), 0.0f);
        if (ImGui::Selectable("Marimba"))
            useInstrument(machine, pad_, makeMarimba(), kMajorScale[pad_]);
        if (ImGui::Selectable("Tabla Dayan"))
            useInstrument(machine, pad_, makeTablaDayan(), 0.0f);
        if (ImGui::Selectable("Tabla Bayan"))
            useInstrument(machine, pad_, makeTablaBayan(), 0.0f);
        if (ImGui::Selectable("Rock Kick"))
            useInstrument(machine, pad_, makeRockKick(), 0.0f);
        if (ImGui::Selectable("Jazz Kick"))
            useInstrument(machine, pad_, makeJazzKick(), 0.0f);
        if (ImGui::Selectable("Snare"))
            useInstrument(machine, pad_, makeSnare(), 0.0f);
        if (ImGui::Selectable("Hi-Hat"))
            useInstrument(machine, pad_, makeHiHat(), 0.0f);
        if (ImGui::Selectable("Thin Crash"))
            useInstrument(machine, pad_, makeThinCrash(), 0.0f);
        if (ImGui::Selectable("Medium Crash"))
            useInstrument(machine, pad_, makeMediumCrash(), 0.0f);
        if (ImGui::Selectable("Tambourine"))
            useInstrument(machine, pad_, makeTambourine(), 0.0f);
        if (ImGui::Selectable("Tambourine Double"))
            useInstrument(machine, pad_, makeTambourineDouble(), 0.0f);
        if (ImGui::Selectable("Headless Tambourine"))
            useInstrument(machine, pad_, makeTambourineHeadless(), 0.0f);
        if (ImGui::Selectable("Headless Double"))
            useInstrument(machine, pad_, makeTambourineHeadlessDouble(), 0.0f);
        ImGui::EndCombo();
    }

    // Instrument presets (see Memory.h): what the pad plays, its settings and its place in the room.
    ImGui::TextUnformatted("Instrument preset");
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 2.0f);
    std::string presetError;
    if (auto name = presets_.load("Load", [&memory] { return memory.instrumentPresets(); })) {
        const bool ok = memory.loadInstrument(machine, pad_, *name, presetError);
        presets_.report(ok, "Pad " + std::to_string(pad_ + 1) + " plays " + *name, presetError);
    }
    ImGui::SameLine();
    if (auto name = presets_.saveAs("Save As", machine.padSoundName(pad_),
                                    [&memory](const std::string& n) { return memory.instrumentExists(n); })) {
        const bool ok = memory.saveInstrumentAs(machine, pad_, *name, presetError);
        presets_.report(ok, "Saved pad " + std::to_string(pad_ + 1) + " as the preset " + *name, presetError);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(the song keeps its own copy: save the song on the Main tab)");
    presets_.drawMessage();

    float pitch = machine.padPitch(pad_);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (ImGui::SliderFloat("Pad pitch (or hold F3 and use the strip)", &pitch, -24.0f, 24.0f, "%+.0f semitones"))
        machine.setPadPitch(pad_, std::round(pitch));

    // Where the pad stands in the room (Main tab: the room, the listener and the origin).
    const PadSettings& settings = machine.padSettings(pad_);
    bool inRoom = settings.inRoom;
    if (ImGui::Checkbox("In the room (off: dry, with its Pan)", &inRoom))
        machine.setPadParam(pad_, PadParam::InRoom, inRoom ? 1.0f : 0.0f);
    if (inRoom) {
        auto coordinate = [&](const char* name, PadParam param, float value) {
            const PadParamRange range = padParamRange(param);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
            if (ImGui::SliderFloat(name, &value, range.min, range.max, "%+.2f m"))
                machine.setPadParam(pad_, param, value);
        };
        coordinate("Room X (right of the origin)", PadParam::RoomX, settings.roomX);
        coordinate("Room Y (towards the front wall)", PadParam::RoomY, settings.roomY);
        coordinate("Room Z (above the origin)", PadParam::RoomZ, settings.roomZ);
    }

    drawEffects(machine, pad_);

    current = machine.padPatch(pad_);
    float& clickVelocity = clickVelocity_[static_cast<std::size_t>(pad_)];
    auto clickVelocitySlider = [&] {
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
        ImGui::SliderFloat("Velocity of a mouse click", &clickVelocity, 0.05f, 1.0f, "%.2f");
    };
    if (current == nullptr) { // a sample: no instrument settings, so here
        clickVelocitySlider();
        return;
    }

    SynthPatch patch = *current;
    bool changed = false;
    ImGui::PushID(pad_);
    for (PatchNode& node : patch.nodes) {
        const NodeInfo& info = nodeInfo(node.type);
        if (info.params.empty())
            continue;
        ImGui::PushID(node.id);
        if (ImGui::TreeNode(info.name)) {
            for (std::size_t p = 0; p < info.params.size(); ++p)
                changed |= settingSlider(info.params[p], node.params[p]);
            if (node.type == NodeType::Output)
                clickVelocitySlider(); // of the test app, not the instrument
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if (ImGui::TreeNode("Links")) {
        int remove = -1;
        for (std::size_t i = 0; i < patch.links.size(); ++i) {
            PatchLink& link = patch.links[i];
            const NodeInfo& from = nodeInfo(patch.findNode(link.from)->type);
            const NodeInfo& to = nodeInfo(patch.findNode(link.to)->type);
            const OutputInfo& output = from.outputs[link.fromOutput];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("x"))
                remove = static_cast<int>(i);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
            if (output.kind == PortKind::Contact) {
                ImGui::TextUnformatted("touches");
            } else {
                const float lowest = output.kind == PortKind::Control ? -1.0f : 0.0f;
                const float highest = output.kind == PortKind::Sound ? 4.0f : 1.0f;
                changed |= ImGui::SliderFloat("##amount", &link.amount, lowest, highest, "%.2f");
            }
            ImGui::SameLine();
            ImGui::Text("%s %s -> %s %s", from.name, output.name, to.name,
                        output.kind == PortKind::Control ? to.params[link.toParam].name : "");
            ImGui::PopID();
        }
        if (remove >= 0) {
            patch.links.erase(patch.links.begin() + remove);
            changed = true;
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
    if (changed) {
        std::string error;
        machine.setPadPatch(pad_, std::move(patch), error);
    }
}

} // namespace totem::testapp
