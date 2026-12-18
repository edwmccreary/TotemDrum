#include "InstrumentPanel.h"

#include <imgui.h>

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

} // namespace

void InstrumentPanel::draw(app::DrumMachine& machine) {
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
        ImGui::EndCombo();
    }
    float pitch = machine.padPitch(pad_);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    if (ImGui::SliderFloat("Pad pitch (or hold F3 and use the strip)", &pitch, -24.0f, 24.0f, "%+.0f semitones"))
        machine.setPadPitch(pad_, std::round(pitch));

    current = machine.padPatch(pad_);
    if (current == nullptr)
        return;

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
