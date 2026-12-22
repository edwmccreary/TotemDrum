#include "totem/app/PadParameters.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace totem::app {

namespace {

// Lower comes first in the pages: what makes the sound, then what plays it, then the rest.
int nodeOrder(NodeType type) {
    switch (type) {
    case NodeType::Head:
    case NodeType::Bar:
    case NodeType::Cymbal: return 0;
    case NodeType::Tube: return 1;
    case NodeType::Noise:
    case NodeType::Rattle:
    case NodeType::Jingles: return 2;
    case NodeType::Filter:
    case NodeType::Drive:
    case NodeType::Swing: return 3;
    case NodeType::Striker: return 4;
    case NodeType::MutingHand:
    case NodeType::ForceInput:
    case NodeType::Stop:
    case NodeType::Scraper: return 5;
    default: return 6;
    }
}

// What a node is called on its own: an Output that hears something other than a plain Sound output
// (a cymbal's Tone) is called after it, so two Outputs can be told apart.
std::string baseName(const SynthPatch& patch, const PatchNode& node) {
    if (node.type == NodeType::Output)
        for (const PatchLink& l : patch.links)
            if (l.to == node.id)
                if (const PatchNode* from = patch.findNode(l.from)) {
                    const auto outputs = nodeInfo(from->type).outputs;
                    if (l.fromOutput < outputs.size() && std::string(outputs[l.fromOutput].name) != "Sound")
                        return outputs[l.fromOutput].name;
                    break;
                }
    return nodeInfo(node.type).name;
}

// What the node is called on the pages: its base name, and when the instrument has more than one
// of that name, a number after all but the first ("Cymbal", "Cymbal 2").
std::string nodeName(const SynthPatch& patch, const PatchNode& node) {
    const std::string base = baseName(patch, node);
    int number = 1;
    for (const PatchNode& other : patch.nodes) {
        if (&other == &node)
            break;
        if (baseName(patch, other) == base)
            ++number;
    }
    return number == 1 ? base : base + " " + std::to_string(number);
}

// The node's settings from `first`, at most `count` of them.
void addSettings(std::vector<PadParameter>& page, const SynthPatch& patch, const PatchNode& node, std::size_t first,
                 std::size_t count) {
    const NodeInfo& info = nodeInfo(node.type);
    const std::string base = baseName(patch, node);
    std::string label = base; // one word a line: larger on the display...
    std::replace(label.begin(), label.end(), ' ', '\n');
    label += nodeName(patch, node).substr(base.size()); // ...but " 2" stays on the name's line
    for (std::size_t p = first; p < info.params.size() && p < first + count; ++p) {
        LevelTarget t;
        t.kind = LevelTarget::Kind::Node;
        t.node = node.id;
        t.param = static_cast<std::uint8_t>(p);
        std::string setting = info.params[p].name;
        std::replace(setting.begin(), setting.end(), ' ', '\n');
        page.push_back({label + "\n" + setting, t});
    }
}

void addName(ParameterPage& page, const std::string& name) { page.name += (page.name.empty() ? "" : "\n") + name; }

} // namespace

std::vector<ParameterPage> parameterPages(const SynthPatch* patch) {
    std::vector<ParameterPage> pages(2);
    ParameterPage& first = pages[0];
    ParameterPage& room = pages[1]; // where the pad stands in the room
    first.name = "Pad";
    room.name = "Room";
    auto pad = [](ParameterPage& page, const char* name, PadParam param) {
        LevelTarget t;
        t.kind = LevelTarget::Kind::Pad;
        t.padParam = param;
        page.settings.push_back({name, t});
    };
    pad(room, "In\nroom", PadParam::InRoom);
    pad(room, "Room\nX", PadParam::RoomX);
    pad(room, "Room\nY", PadParam::RoomY);
    pad(room, "Room\nZ", PadParam::RoomZ);
    pad(first, "Pitch", PadParam::Tune);
    pad(first, "Level", PadParam::Gain);
    pad(first, "Pan", PadParam::Pan);
    if (patch == nullptr) {
        pad(first, "Attack", PadParam::Attack);
        pad(first, "Release", PadParam::Release);
        pad(first, "Velocity", PadParam::VelocitySensitivity);
        pad(first, "Gate", PadParam::PlayMode);
        pad(first, "Choke", PadParam::ChokeGroup);
        return pages;
    }

    std::vector<const PatchNode*> nodes;
    for (const PatchNode& n : patch->nodes)
        if (!nodeInfo(n.type).params.empty())
            nodes.push_back(&n);
    std::stable_sort(nodes.begin(), nodes.end(),
                     [](const PatchNode* a, const PatchNode* b) { return nodeOrder(a->type) < nodeOrder(b->type); });

    std::vector<bool> own(pages.size(), false); // a node's pages of its own: no other node joins them
    for (const PatchNode* n : nodes) {
        const std::size_t count = nodeInfo(n->type).params.size();
        const std::string name = nodeName(*patch, *n);
        if (count > kParametersPerPage) { // pages of its own
            const std::size_t parts = (count + kParametersPerPage - 1) / kParametersPerPage;
            for (std::size_t part = 0; part < parts; ++part) {
                ParameterPage& page = pages.emplace_back();
                own.push_back(true);
                page.name = name + "\n" + std::to_string(part + 1) + "/" + std::to_string(parts);
                addSettings(page.settings, *patch, *n, part * kParametersPerPage, kParametersPerPage);
            }
            continue;
        }
        auto fits = [count](const ParameterPage& page) { return page.settings.size() + count <= kParametersPerPage; };
        ParameterPage* page = nullptr;
        if (n->type == NodeType::Output && fits(pages[0])) // beside the pad's own level
            page = &pages[0];
        for (std::size_t i = 2; page == nullptr && i < pages.size(); ++i) // the first page with room
            if (!own[i] && fits(pages[i]))
                page = &pages[i];
        if (page == nullptr) {
            page = &pages.emplace_back();
            own.push_back(false);
        }
        if (page != &pages[0])
            addName(*page, name);
        addSettings(page->settings, *patch, *n, 0, count);
    }
    return pages;
}

std::vector<PadParameter> allParameters(const SynthPatch* patch) {
    std::vector<PadParameter> all;
    for (const ParameterPage& page : parameterPages(patch))
        all.insert(all.end(), page.settings.begin(), page.settings.end());
    return all;
}

float padParamValue(const PadSettings& s, PadParam param) {
    switch (param) {
    case PadParam::Gain: return s.gain;
    case PadParam::Pan: return s.pan;
    case PadParam::Tune: return s.tuneSemitones;
    case PadParam::Attack: return s.attackMs;
    case PadParam::Release: return s.releaseMs;
    case PadParam::VelocitySensitivity: return s.velocitySensitivity;
    case PadParam::PressureToGain: return s.pressureToGain;
    case PadParam::ChokeGroup: return static_cast<float>(s.chokeGroup);
    case PadParam::PlayMode: return s.playMode == PlayMode::Gate ? 1.0f : 0.0f;
    case PadParam::InRoom: return s.inRoom ? 1.0f : 0.0f;
    case PadParam::RoomX: return s.roomX;
    case PadParam::RoomY: return s.roomY;
    case PadParam::RoomZ: return s.roomZ;
    }
    return 0.0f;
}

std::string formatParameter(const SynthPatch* patch, const PadSettings& settings, const LevelTarget& target) {
    char text[48] = "";
    if (target.kind == LevelTarget::Kind::Pad) {
        const float v = padParamValue(settings, target.padParam);
        switch (target.padParam) {
        case PadParam::Tune: std::snprintf(text, sizeof(text), "%+.0f st", v); break;
        case PadParam::Attack:
        case PadParam::Release: std::snprintf(text, sizeof(text), "%.0f ms", v); break;
        case PadParam::PlayMode: std::snprintf(text, sizeof(text), "%s", v > 0.5f ? "gate" : "one shot"); break;
        case PadParam::ChokeGroup: std::snprintf(text, sizeof(text), "%.0f", v); break;
        case PadParam::InRoom: std::snprintf(text, sizeof(text), "%s", v > 0.5f ? "in the room" : "dry"); break;
        case PadParam::RoomX:
        case PadParam::RoomY:
        case PadParam::RoomZ: std::snprintf(text, sizeof(text), "%+.2f m", v); break;
        case PadParam::Pan:
            if (settings.inRoom) {
                std::snprintf(text, sizeof(text), "(in the room)");
                break;
            }
            std::snprintf(text, sizeof(text), "%.2f", v);
            break;
        default: std::snprintf(text, sizeof(text), "%.2f", v); break;
        }
    } else if (target.kind == LevelTarget::Kind::Node && patch != nullptr) {
        if (const PatchNode* node = patch->findNode(target.node)) {
            const ParamInfo& info = nodeInfo(node->type).params[target.param];
            const float v = info.toValue(node->params[target.param]);
            std::snprintf(text, sizeof(text), info.whole || info.max >= 100.0f ? "%.0f %s" : "%.2f %s", v, info.unit);
        }
    }
    return text;
}

} // namespace totem::app
