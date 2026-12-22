#include "totem/app/PadParameters.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace totem::app {

namespace {

PadParameter padParameter(const char* name, PadParam param) {
    LevelTarget t;
    t.kind = LevelTarget::Kind::Pad;
    t.padParam = param;
    return {name, t};
}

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

void addNode(ParameterPage& page, const PatchNode& node) {
    const NodeInfo& info = nodeInfo(node.type);
    for (std::size_t p = 0; p < info.params.size(); ++p) {
        LevelTarget t;
        t.kind = LevelTarget::Kind::Node;
        t.node = node.id;
        t.param = static_cast<std::uint8_t>(p);
        std::string name = std::string(info.name) + "\n" + info.params[p].name;
        std::replace(name.begin(), name.end(), ' ', '\n'); // one word a line: larger on the display
        page.push_back({name, t});
    }
}

} // namespace

std::vector<ParameterPage> parameterPages(const SynthPatch* patch) {
    std::vector<ParameterPage> pages(2);
    ParameterPage& first = pages[0];
    ParameterPage& room = pages[1]; // where the pad stands in the room
    room.push_back(padParameter("In\nroom", PadParam::InRoom));
    room.push_back(padParameter("Room\nX", PadParam::RoomX));
    room.push_back(padParameter("Room\nY", PadParam::RoomY));
    room.push_back(padParameter("Room\nZ", PadParam::RoomZ));
    first.push_back(padParameter("Pitch", PadParam::Tune));
    first.push_back(padParameter("Level", PadParam::Gain));
    first.push_back(padParameter("Pan", PadParam::Pan));
    if (patch == nullptr) {
        first.push_back(padParameter("Attack", PadParam::Attack));
        first.push_back(padParameter("Release", PadParam::Release));
        first.push_back(padParameter("Velocity", PadParam::VelocitySensitivity));
        first.push_back(padParameter("Gate", PadParam::PlayMode));
        first.push_back(padParameter("Choke", PadParam::ChokeGroup));
        return pages;
    }

    std::vector<const PatchNode*> nodes;
    for (const PatchNode& n : patch->nodes)
        if (!nodeInfo(n.type).params.empty())
            nodes.push_back(&n);
    std::stable_sort(nodes.begin(), nodes.end(),
                     [](const PatchNode* a, const PatchNode* b) { return nodeOrder(a->type) < nodeOrder(b->type); });

    // Each node on one page: the first with room for it, else a new one. If that leaves a node
    // out, again, trying the first page (after the pad's own settings) before a new one.
    auto pack = [&nodes](std::vector<ParameterPage> laid, bool firstPageSooner, bool& all) {
        all = true;
        for (const PatchNode* n : nodes) {
            const std::size_t count = nodeInfo(n->type).params.size();
            auto fits = [count](const ParameterPage& page) { return page.size() + count <= kParametersPerPage; };
            ParameterPage* page = nullptr;
            if (n->type == NodeType::Output && fits(laid[0]))
                page = &laid[0];
            for (std::size_t i = 2; page == nullptr && i < laid.size(); ++i) // the first page with space
                if (fits(laid[i]))
                    page = &laid[i];
            if (page == nullptr && firstPageSooner && fits(laid[0]))
                page = &laid[0];
            if (page == nullptr) {
                if (laid.size() == kMaxParameterPages) {
                    all = false; // no more pad buttons
                    continue;
                }
                page = &laid.emplace_back();
            }
            addNode(*page, *n);
        }
        return laid;
    };
    bool all = false;
    auto laid = pack(pages, false, all);
    if (!all)
        laid = pack(pages, true, all);
    return laid;
}

std::vector<PadParameter> allParameters(const SynthPatch* patch) {
    std::vector<PadParameter> all;
    for (const ParameterPage& page : parameterPages(patch))
        all.insert(all.end(), page.begin(), page.end());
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
