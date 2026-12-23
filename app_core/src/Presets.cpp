#include "totem/app/Presets.h"

#include "totem/app/DrumMachine.h"
#include "totem/app/PadParameters.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace totem::app {

using Json = nlohmann::ordered_json; // keeps the keys in the order written, for people reading the files

namespace {

constexpr int kVersion = 1;
constexpr const char* kInstrumentKind = "TotemDrum instrument";
constexpr const char* kRoomKind = "TotemDrum room";
constexpr int kNumPadParams = static_cast<int>(PadParam::RoomZ) + 1;

// A float to 6 significant digits, e.g. 0.3 not 0.30000001, and 4 not 4.000001: a setting read and
// written again (through its 0..1 scale) is written the same. Far finer than can be heard or seen.
double number(float value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(value));
    return std::strtod(text, nullptr);
}

Json point(RoomVec p) { return Json{{"x", number(p.x)}, {"y", number(p.y)}, {"z", number(p.z)}}; }

RoomVec readPoint(const Json& j, RoomVec fallback) {
    if (!j.is_object())
        return fallback;
    return {j.value("x", fallback.x), j.value("y", fallback.y), j.value("z", fallback.z)};
}

// Checks the file is what it should be: kind and a version this program can read.
bool checkKind(const Json& j, const char* kind, std::string& error) {
    if (!j.is_object() || j.value("kind", std::string()) != kind) {
        error = std::string("not a ") + kind + " file";
        return false;
    }
    if (j.value("version", 0) > kVersion) {
        error = "made by a newer TotemDrum (version " + std::to_string(j.value("version", 0)) + ")";
        return false;
    }
    return true;
}

Json patchNodes(const SynthPatch& patch) {
    Json nodes = Json::array();
    for (const PatchNode& node : patch.nodes) {
        const NodeInfo& info = nodeInfo(node.type);
        Json settings = Json::object();
        for (std::size_t p = 0; p < info.params.size(); ++p)
            settings[info.params[p].name] = number(info.params[p].toValue(node.params[p]));
        nodes.push_back({{"id", node.id},
                         {"type", info.name},
                         {"x", number(node.x)},
                         {"y", number(node.y)},
                         {"settings", std::move(settings)}});
    }
    return nodes;
}

Json patchLinks(const SynthPatch& patch) {
    Json links = Json::array();
    for (const PatchLink& link : patch.links) {
        const PatchNode* from = patch.findNode(link.from);
        const PatchNode* to = patch.findNode(link.to);
        if (from == nullptr || to == nullptr)
            continue;
        const NodeInfo& source = nodeInfo(from->type);
        if (link.fromOutput >= source.outputs.size())
            continue;
        const OutputInfo& output = source.outputs[link.fromOutput];
        Json j{{"from", link.from}, {"output", output.name}, {"to", link.to}};
        if (output.kind == PortKind::Control && link.toParam < nodeInfo(to->type).params.size())
            j["setting"] = nodeInfo(to->type).params[link.toParam].name;
        if (output.kind != PortKind::Contact)
            j["amount"] = number(link.amount);
        links.push_back(std::move(j));
    }
    return links;
}

// A setting's name in files saved before it was renamed, or nullptr.
const char* oldName(NodeType type, const std::string& name) {
    if (type == NodeType::Scraper && name == "Stickiness")
        return "Grip";
    return nullptr;
}

bool readPatch(const Json& j, SynthPatch& patch, std::string& error) {
    const Json& nodes = j.contains("nodes") ? j["nodes"] : Json::array();
    for (const Json& n : nodes) {
        const std::string type = n.value("type", std::string());
        int found = -1;
        for (int t = 0; t < static_cast<int>(NodeType::Count); ++t)
            if (type == nodeInfo(static_cast<NodeType>(t)).name)
                found = t;
        if (found < 0) {
            error = "unknown part \"" + type + "\"";
            return false;
        }
        if (patch.nodes.size() >= kMaxPatchNodes) {
            error = "too many parts";
            return false;
        }
        PatchNode node;
        node.id = n.value("id", std::uint16_t{0});
        if (node.id == 0 || patch.findNode(node.id) != nullptr) {
            error = "two parts have the same number";
            return false;
        }
        node.type = static_cast<NodeType>(found);
        node.x = n.value("x", 0.0f);
        node.y = n.value("y", 0.0f);
        const NodeInfo& info = nodeInfo(node.type);
        const Json& settings = n.contains("settings") ? n["settings"] : Json::object();
        for (std::size_t p = 0; p < info.params.size(); ++p) {
            const ParamInfo& param = info.params[p];
            const char* old = oldName(node.type, param.name);
            const std::string name = old != nullptr && !settings.contains(param.name) ? old : param.name;
            node.params[p] = param.toNormalised(settings.value(name, param.initial)); // a missing one: as new
        }
        patch.nodes.push_back(node);
    }

    const Json& links = j.contains("links") ? j["links"] : Json::array();
    for (const Json& l : links) {
        PatchLink link;
        link.from = l.value("from", std::uint16_t{0});
        link.to = l.value("to", std::uint16_t{0});
        const PatchNode* from = patch.findNode(link.from);
        const PatchNode* to = patch.findNode(link.to);
        if (from == nullptr || to == nullptr) {
            error = "a link to a part that isn't there";
            return false;
        }
        const NodeInfo& source = nodeInfo(from->type);
        const std::string output = l.value("output", std::string());
        std::size_t o = 0;
        while (o < source.outputs.size() && output != source.outputs[o].name)
            ++o;
        if (o == source.outputs.size()) {
            error = std::string(source.name) + " has no output \"" + output + "\"";
            return false;
        }
        link.fromOutput = static_cast<std::uint8_t>(o);
        if (source.outputs[o].kind == PortKind::Control) {
            const NodeInfo& target = nodeInfo(to->type);
            const std::string setting = l.value("setting", std::string());
            std::size_t p = 0;
            auto named = [&](std::size_t i) {
                const char* old = oldName(to->type, target.params[i].name);
                return setting == target.params[i].name || (old != nullptr && setting == old);
            };
            while (p < target.params.size() && !named(p))
                ++p;
            if (p == target.params.size()) {
                error = std::string(target.name) + " has no setting \"" + setting + "\"";
                return false;
            }
            link.toParam = static_cast<std::uint8_t>(p);
        }
        link.amount = l.value("amount", 1.0f);
        std::string why;
        if (!patch.connect(link, why)) {
            error = "a link can't be made: " + why;
            return false;
        }
    }
    return true;
}

// Only the slots in use, in order; a setting by its name, in its own unit.
Json effectsJson(const PadEffects& effects) {
    Json list = Json::array();
    for (const EffectSettings& e : effects) {
        if (e.type == EffectType::None)
            continue;
        const EffectInfo& info = effectInfo(e.type);
        Json settings = Json::object();
        for (std::size_t p = 0; p < info.params.size(); ++p) {
            const EffectParamInfo& param = info.params[p];
            if (!param.choices.empty()) // a choice by its name: "1/8 D", "On"
                settings[param.name] = param.choices[static_cast<std::size_t>(
                    std::clamp(static_cast<int>(e.params[p]), 0, static_cast<int>(param.choices.size()) - 1))];
            else
                settings[param.name] = number(e.params[p]);
        }
        list.push_back({{"type", info.name},
                        {"place", e.place == EffectPlace::BeforeRoom ? "before room" : "after room"},
                        {"on", e.on},
                        {"settings", std::move(settings)}});
    }
    return list;
}

bool readEffects(const Json& list, PadEffects& effects, std::string& error) {
    effects = {};
    std::size_t slot = 0;
    for (const Json& j : list) {
        if (slot >= effects.size()) {
            error = "too many effects";
            return false;
        }
        const std::string type = j.value("type", std::string());
        int found = -1;
        for (int t = 1; t < static_cast<int>(EffectType::Count); ++t)
            if (type == effectInfo(static_cast<EffectType>(t)).name)
                found = t;
        if (found < 0) {
            error = "unknown effect \"" + type + "\"";
            return false;
        }
        EffectSettings e = makeEffect(static_cast<EffectType>(found),
                                      j.value("place", std::string()) == "before room" ? EffectPlace::BeforeRoom
                                                                                       : EffectPlace::AfterRoom);
        e.on = j.value("on", true);
        const Json& settings = j.contains("settings") ? j["settings"] : Json::object();
        const EffectInfo& info = effectInfo(e.type);
        for (std::size_t p = 0; p < info.params.size(); ++p) {
            const EffectParamInfo& param = info.params[p];
            if (!settings.contains(param.name))
                continue; // as new
            const Json& v = settings[param.name];
            if (v.is_string()) {
                for (std::size_t c = 0; c < param.choices.size(); ++c)
                    if (v.get<std::string>() == param.choices[c])
                        e.params[p] = static_cast<float>(c);
            } else if (v.is_number()) {
                e.params[p] = clampEffectParam(e.type, static_cast<int>(p), v.get<float>());
            }
        }
        effects[slot++] = e;
    }
    return true;
}

Json padJson(const PadSettings& s) {
    return Json{{"level", number(s.gain)},
                {"pan", number(s.pan)},
                {"pitch", number(s.tuneSemitones)},
                {"attackMs", number(s.attackMs)},
                {"releaseMs", number(s.releaseMs)},
                {"velocitySensitivity", number(s.velocitySensitivity)},
                {"pressureToLevel", number(s.pressureToGain)},
                {"chokeGroup", s.chokeGroup},
                {"playMode", s.playMode == PlayMode::Gate ? "gate" : "one shot"}};
}

void readPad(const Json& j, PadSettings& s) {
    if (!j.is_object())
        return;
    applyPadParam(s, PadParam::Gain, j.value("level", s.gain));
    applyPadParam(s, PadParam::Pan, j.value("pan", s.pan));
    applyPadParam(s, PadParam::Tune, j.value("pitch", s.tuneSemitones));
    applyPadParam(s, PadParam::Attack, j.value("attackMs", s.attackMs));
    applyPadParam(s, PadParam::Release, j.value("releaseMs", s.releaseMs));
    applyPadParam(s, PadParam::VelocitySensitivity, j.value("velocitySensitivity", s.velocitySensitivity));
    applyPadParam(s, PadParam::PressureToGain, j.value("pressureToLevel", s.pressureToGain));
    applyPadParam(s, PadParam::ChokeGroup, static_cast<float>(j.value("chokeGroup", s.chokeGroup)));
    s.playMode = j.value("playMode", std::string("gate")) == "one shot" ? PlayMode::OneShot : PlayMode::Gate;
}

} // namespace

// --- Files --------------------------------------------------------------------------------------

std::string instrumentToJson(const InstrumentPreset& preset, const std::string& sampleFile) {
    const PadSettings& s = preset.settings;
    Json j{{"kind", kInstrumentKind}, {"version", kVersion}, {"name", preset.name}};
    if (preset.patch)
        j["sound"] = "instrument";
    else if (!sampleFile.empty())
        j["sound"] = "sample";
    else
        j["sound"] = "none";
    if (!preset.patch && !sampleFile.empty())
        j["sample"] = sampleFile;
    j["pad"] = padJson(s);
    j["room"] = Json{{"inRoom", s.inRoom}, {"place", point({s.roomX, s.roomY, s.roomZ})}};
    j["effects"] = effectsJson(preset.effects);
    if (preset.patch) {
        j["nodes"] = patchNodes(*preset.patch);
        j["links"] = patchLinks(*preset.patch);
    }
    return j.dump(2) + "\n";
}

bool instrumentFromJson(const std::string& text, const std::filesystem::path& samples, InstrumentPreset& preset,
                        std::string& error) {
    try {
        const Json j = Json::parse(text);
        if (!checkKind(j, kInstrumentKind, error))
            return false;
        InstrumentPreset p;
        p.name = j.value("name", std::string());
        p.settings.inRoom = true;
        readPad(j.contains("pad") ? j["pad"] : Json(), p.settings);
        if (j.contains("room") && j["room"].is_object()) {
            const Json& room = j["room"];
            p.settings.inRoom = room.value("inRoom", true);
            const RoomVec place = readPoint(room.contains("place") ? room["place"] : Json(),
                                            {p.settings.roomX, p.settings.roomY, p.settings.roomZ});
            applyPadParam(p.settings, PadParam::RoomX, place.x);
            applyPadParam(p.settings, PadParam::RoomY, place.y);
            applyPadParam(p.settings, PadParam::RoomZ, place.z);
        }
        if (j.contains("effects") && !readEffects(j["effects"], p.effects, error))
            return false;
        const std::string sound = j.value("sound", std::string("none"));
        if (sound == "instrument") {
            SynthPatch patch;
            patch.name = p.name;
            if (!readPatch(j, patch, error))
                return false;
            p.patch = std::move(patch);
        } else if (sound == "sample") {
            const std::string file = j.value("sample", std::string());
            if (file.empty()) {
                error = "the sample's file isn't named";
                return false;
            }
            p.sample = samples / std::filesystem::path(std::u8string(file.begin(), file.end()));
        }
        preset = std::move(p);
        return true;
    } catch (const std::exception& e) {
        error = std::string("can't read it: ") + e.what();
        return false;
    }
}

std::string roomToJson(const RoomPreset& preset) {
    const RoomSettings& s = preset.settings;
    const Json j{{"kind", kRoomKind},
                 {"version", kVersion},
                 {"name", preset.name},
                 {"width", number(s.width)},
                 {"depth", number(s.depth)},
                 {"height", number(s.height)},
                 {"bounce", number(s.bounce)},
                 {"tone", number(s.tone)},
                 {"origin", point(s.origin)},
                 {"listener", point(s.listener)},
                 {"facing", number(s.facing)},
                 {"allowOutside", s.allowOutside}};
    return j.dump(2) + "\n";
}

bool roomFromJson(const std::string& text, RoomPreset& preset, std::string& error) {
    try {
        const Json j = Json::parse(text);
        if (!checkKind(j, kRoomKind, error))
            return false;
        RoomPreset p;
        p.name = j.value("name", std::string());
        RoomSettings& s = p.settings;
        // Through applyRoomParam, so each is kept to its range.
        applyRoomParam(s, RoomParam::Width, j.value("width", s.width));
        applyRoomParam(s, RoomParam::Depth, j.value("depth", s.depth));
        applyRoomParam(s, RoomParam::Height, j.value("height", s.height));
        applyRoomParam(s, RoomParam::Bounce, j.value("bounce", s.bounce));
        applyRoomParam(s, RoomParam::Tone, j.value("tone", s.tone));
        const RoomVec origin = readPoint(j.contains("origin") ? j["origin"] : Json(), s.origin);
        applyRoomParam(s, RoomParam::OriginX, origin.x);
        applyRoomParam(s, RoomParam::OriginY, origin.y);
        applyRoomParam(s, RoomParam::OriginZ, origin.z);
        const RoomVec listener = readPoint(j.contains("listener") ? j["listener"] : Json(), s.listener);
        applyRoomParam(s, RoomParam::ListenerX, listener.x);
        applyRoomParam(s, RoomParam::ListenerY, listener.y);
        applyRoomParam(s, RoomParam::ListenerZ, listener.z);
        applyRoomParam(s, RoomParam::Facing, j.value("facing", s.facing));
        applyRoomParam(s, RoomParam::AllowOutside, j.value("allowOutside", s.allowOutside) ? 1.0f : 0.0f);
        preset = std::move(p);
        return true;
    } catch (const std::exception& e) {
        error = std::string("can't read it: ") + e.what();
        return false;
    }
}

// --- A drum machine -----------------------------------------------------------------------------

InstrumentPreset padInstrument(const DrumMachine& machine, int pad) {
    InstrumentPreset preset;
    preset.name = machine.padSoundName(pad);
    if (const SynthPatch* patch = machine.padPatch(pad))
        preset.patch = *patch;
    else if (machine.padSample(pad) != nullptr)
        preset.sample = machine.padSamplePath(pad);
    preset.settings = machine.padSettings(pad);
    preset.effects = machine.padEffects(pad);
    return preset;
}

bool usePadInstrument(DrumMachine& machine, int pad, const InstrumentPreset& preset, std::string& error) {
    bool ok = true;
    if (preset.patch) {
        SynthPatch patch = *preset.patch;
        patch.name = preset.name;
        if (!machine.setPadPatch(pad, std::move(patch), error)) {
            machine.clearPadPatch(pad);
            ok = false;
        }
        machine.setPadSample(pad, nullptr);
    } else {
        machine.clearPadPatch(pad);
        if (preset.sample.empty())
            machine.setPadSample(pad, nullptr);
        else if (std::string why; !machine.loadSample(pad, preset.sample, why, preset.name)) {
            const std::u8string file = preset.sample.filename().u8string();
            error = "sample " + std::string(file.begin(), file.end()) + ": " + why;
            machine.setPadSample(pad, nullptr);
            ok = false;
        }
    }
    machine.setPadEffects(pad, preset.effects);
    // Only what differs, so loading a song doesn't flood the engine with commands.
    const PadSettings now = machine.padSettings(pad);
    for (int p = 0; p < kNumPadParams; ++p) {
        const auto param = static_cast<PadParam>(p);
        const float value = padParamValue(preset.settings, param);
        if (value != padParamValue(now, param))
            machine.setPadParam(pad, param, value);
    }
    return ok;
}

RoomPreset machineRoom(const DrumMachine& machine, std::string name) {
    RoomPreset preset{std::move(name), machine.roomSettings()};
    preset.settings.headphones = false;
    return preset;
}

void useRoom(DrumMachine& machine, const RoomPreset& preset) {
    for (int p = 0; p < kNumRoomParams; ++p) {
        const auto param = static_cast<RoomParam>(p);
        if (param == RoomParam::Headphones)
            continue;
        const float value = roomParamValue(preset.settings, param);
        if (value != roomParamValue(machine.roomSettings(), param))
            machine.setRoomParam(param, value);
    }
}

// --- Ready-made ---------------------------------------------------------------------------------

RoomVec arcPlace(int pad, float height) {
    constexpr float kDegrees = 3.14159265f / 180.0f;
    const RoomSettings room;
    const float angle = (-52.5f + 15.0f * static_cast<float>(pad)) * kDegrees;
    return {room.listener.x + 2.0f * std::sin(angle), room.listener.y + 2.0f * std::cos(angle), height};
}

std::vector<std::string> defaultSongInstruments() {
    return {"Rock Kick",   "Jazz Kick",   "Snare",       "Hi-Hat",
            "Hand Drum",   "Tabla Dayan", "Tabla Bayan", "Headless Double"};
}

std::vector<InstrumentPreset> factoryInstruments() {
    struct Made {
        SynthPatch (*make)();
        RoomVec place;
    };
    // The default song's eight in its arc (kicks on the floor, the tablas played sitting, the
    // tambourine held up), the others round them.
    const Made made[] = {
        {makeRockKick, arcPlace(0, 0.35f)},
        {makeJazzKick, arcPlace(1, 0.35f)},
        {makeSnare, arcPlace(2, 0.65f)},
        {makeHiHat, arcPlace(3, 0.95f)},
        {makeHandDrum, arcPlace(4, 0.7f)},
        {makeTablaDayan, arcPlace(5, 0.5f)},
        {makeTablaBayan, arcPlace(6, 0.5f)},
        {makeTambourineHeadlessDouble, arcPlace(7, 1.2f)},
        {makeMarimba, {0.0f, 1.5f, 0.9f}},
        {makeTambourine, arcPlace(8, 1.2f)},
        {makeTambourineDouble, arcPlace(-1, 1.2f)},
        {makeTambourineHeadless, arcPlace(9, 1.2f)},
        {makeThinCrash, arcPlace(2, 1.5f)},   // up over the snare, by the hi-hat
        {makeMediumCrash, arcPlace(6, 1.6f)}, // up on the other side
    };
    std::vector<InstrumentPreset> presets;
    for (const Made& m : made) {
        InstrumentPreset p;
        p.patch = m.make();
        p.name = p.patch->name;
        p.settings.inRoom = true;
        p.settings.roomX = m.place.x;
        p.settings.roomY = m.place.y;
        p.settings.roomZ = m.place.z;
        presets.push_back(std::move(p));
    }
    return presets;
}

std::vector<RoomPreset> factoryRooms() {
    auto room = [](std::string name, float width, float depth, float height, float bounce, float tone) {
        RoomPreset p{std::move(name), {}};
        p.settings.width = width;
        p.settings.depth = depth;
        p.settings.height = height;
        p.settings.bounce = bounce;
        p.settings.tone = tone;
        return p;
    };
    return {room("Studio", 6.0f, 5.0f, 3.0f, 0.5f, 0.5f), // RoomSettings as it starts
            room("Small Booth", 3.0f, 2.5f, 2.4f, 0.2f, 0.3f),
            room("Living Room", 5.0f, 4.0f, 2.5f, 0.35f, 0.3f),
            room("Tiled Bathroom", 2.5f, 2.2f, 2.4f, 0.85f, 0.9f),
            room("Concert Hall", 28.0f, 30.0f, 14.0f, 0.75f, 0.5f)};
}

} // namespace totem::app
