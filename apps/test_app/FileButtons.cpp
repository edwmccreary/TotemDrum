#include "FileButtons.h"

#include <imgui.h>

#include <algorithm>
#include <cstring>

namespace totem::testapp {

std::optional<std::string> FileButtons::load(const char* label, const std::function<std::vector<std::string>()>& names) {
    std::optional<std::string> chosen;
    ImGui::PushID(this);
    ImGui::PushID(label);
    if (ImGui::Button(label)) {
        names_ = names();
        ImGui::OpenPopup("load");
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 14.0f, 0.0f),
                                        ImVec2(ImGui::GetFontSize() * 30.0f, ImGui::GetFontSize() * 24.0f));
    if (ImGui::BeginPopup("load")) {
        if (names_.empty())
            ImGui::TextDisabled("(nothing saved yet)");
        for (const std::string& name : names_)
            if (ImGui::Selectable(name.c_str()))
                chosen = name;
        ImGui::EndPopup();
    }
    ImGui::PopID();
    ImGui::PopID();
    return chosen;
}

std::optional<std::string> FileButtons::saveAs(const char* label, const std::string& suggestion,
                                               const std::function<bool(const std::string&)>& exists) {
    std::optional<std::string> chosen;
    ImGui::PushID(this);
    ImGui::PushID(label);
    if (ImGui::Button(label)) {
        const std::size_t n = std::min(suggestion.size(), sizeof(text_) - 1);
        std::memcpy(text_, suggestion.data(), n);
        text_[n] = '\0';
        focus_ = true;
        ImGui::OpenPopup(label);
    }
    if (ImGui::BeginPopupModal(label, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Name");
        if (focus_) {
            ImGui::SetKeyboardFocusHere();
            focus_ = false;
        }
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
        const bool enter = ImGui::InputText("##name", text_, sizeof(text_), ImGuiInputTextFlags_EnterReturnsTrue);
        const std::string name = text_;
        const bool empty = name.find_first_not_of(' ') == std::string::npos;
        const bool replaces = !empty && exists(name);
        if (replaces)
            ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "There is one called that already: it will be replaced.");
        ImGui::BeginDisabled(empty);
        if (ImGui::Button(replaces ? "Replace" : "Save") || (enter && !empty)) {
            chosen = name;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    ImGui::PopID();
    return chosen;
}

void FileButtons::report(bool ok, const std::string& done, const std::string& problems) {
    if (!ok) {
        message_ = "Failed: " + problems;
        level_ = 2;
    } else if (!problems.empty()) {
        message_ = done + ", but: " + problems;
        level_ = 1;
    } else {
        message_ = done;
        level_ = 0;
    }
}

void FileButtons::drawMessage() const {
    if (message_.empty())
        return;
    const ImVec4 colours[] = {ImVec4(0.5f, 0.9f, 0.5f, 1.0f), ImVec4(1.0f, 0.8f, 0.3f, 1.0f), ImVec4(1.0f, 0.4f, 0.4f, 1.0f)};
    ImGui::PushStyleColor(ImGuiCol_Text, colours[level_]);
    ImGui::TextWrapped("%s", message_.c_str());
    ImGui::PopStyleColor();
}

} // namespace totem::testapp
