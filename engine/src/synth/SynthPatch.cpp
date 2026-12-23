#include "totem/engine/synth/SynthPatch.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {

constexpr bool kLog = true;
constexpr bool kLinear = false;
constexpr bool kWhole = true;

constexpr OutputInfo kStrikeOut[] = {{"Hit", PortKind::Trigger}, {"Velocity", PortKind::Control}};
// Down: 1 while a finger is on the playing part of the strip (not the pedal), 0 when none is.
constexpr OutputInfo kFingerOut[] = {{"Position", PortKind::Control}, {"Size", PortKind::Control}, {"Down", PortKind::Control}};
constexpr OutputInfo kRestingOut[] = {{"Position", PortKind::Control}, {"Amount", PortKind::Control}};
constexpr OutputInfo kValueOut[] = {{"Value", PortKind::Control}};
constexpr OutputInfo kContactOut[] = {{"Contact", PortKind::Contact}};
// Lift: how much of the time it is off the head, 0..1. Height: how high its tip is off the head, in
// metres (for drawing; linked, a setting moves by that much of its range: very little).
constexpr OutputInfo kStrikerOut[] = {{"Contact", PortKind::Contact}, {"Lift", PortKind::Control}, {"Height", PortKind::Control}};
constexpr OutputInfo kSoundOut[] = {{"Sound", PortKind::Sound}};
constexpr OutputInfo kHeadOut[] = {{"Sound", PortKind::Sound}, {"Air", PortKind::Sound}};
// A cymbal's Tone is its low modes (below 8 times its pitch), which ring as notes; Sound is the rest:
// the wash, the crash and the sizzle. Together they are the whole cymbal.
constexpr OutputInfo kCymbalOut[] = {{"Sound", PortKind::Sound}, {"Tone", PortKind::Sound}};
constexpr OutputInfo kPedalOut[] = {{"Down", PortKind::Control}};
constexpr OutputInfo kScrapeOut[] = {{"Amount", PortKind::Control}, {"Position", PortKind::Control}};
// Clash: the force where they touch, in newtons, one block late. Linked to a Rattle it is the
// sizzle of two cymbals beating against each other.
constexpr OutputInfo kStopOut[] = {{"Contact", PortKind::Contact}, {"Clash", PortKind::Sound}, {"Gap", PortKind::Control}};
constexpr OutputInfo kScraperOut[] = {{"Contact", PortKind::Contact}, {"Slip", PortKind::Sound}};
constexpr OutputInfo kSwingOut[] = {{"Sound", PortKind::Sound}, {"Tilt", PortKind::Control}, {"Drop", PortKind::Control}};

constexpr ParamInfo kLfoParams[] = {{"Rate", "Hz", 0.05f, 30.0f, 5.0f, kLog}};
constexpr ParamInfo kEnvelopeParams[] = {{"Attack", "ms", 0.1f, 2000.0f, 1.0f, kLog},
                                         {"Decay", "ms", 5.0f, 10000.0f, 300.0f, kLog}};
constexpr ParamInfo kStrikerParams[] = {{"Hardness", "", 0.0f, 1.0f, 0.4f, kLinear},
                                        {"Weight", "g", 1.0f, 300.0f, 8.0f, kLog},
                                        {"Position", "", 0.0f, 1.0f, 0.3f, kLinear},
                                        {"Width", "", 0.0f, 0.6f, 0.1f, kLinear},
                                        {"Damping", "", 0.0f, 1.0f, 0.4f, kLinear},
                                        {"Speed", "m/s", 0.5f, 10.0f, 4.0f, kLog},
                                        {"Edge", "", 0.0f, 1.0f, 0.0f, kLinear}, // harder and narrower away from the centre
                                        {"Grip", "", 0.0f, 1.0f, 0.5f, kLinear},
                                        {"Hand", "", 0.0f, 1.0f, 0.0f, kLinear, kWhole}, // 0 lifted, 1 down near the head
                                        {"Press", "", 0.0f, 1.0f, 0.0f, kLinear},
                                        {"Drag", "", 0.0f, 1.0f, 0.0f, kLinear}};
constexpr ParamInfo kHandParams[] = {{"Position", "", 0.0f, 1.0f, 0.5f, kLinear},
                                     {"Amount", "", 0.0f, 1.0f, 0.0f, kLinear},
                                     {"Width", "", 0.0f, 0.6f, 0.15f, kLinear}};
constexpr ParamInfo kForceParams[] = {{"Strength", "x", 0.01f, 10.0f, 1.0f, kLog},
                                      {"Position", "", 0.0f, 1.0f, 0.3f, kLinear},
                                      {"Width", "", 0.0f, 0.6f, 0.05f, kLinear}};
constexpr ParamInfo kPedalParams[] = {{"Zone", "", 0.1f, 0.6f, 1.0f / 3.0f, kLinear}, // share of the strip, from the bottom
                                      {"Drop", "s", 0.02f, 1.0f, 0.12f, kLog}};
// Open: 0 = pressed firmly together, kStopTouches (0.6) = just touching, 1 = Gap apart.
constexpr ParamInfo kStopParams[] = {{"Open", "", 0.0f, 1.0f, 1.0f, kLinear},
                                     {"Gap", "mm", 0.1f, 20.0f, 3.0f, kLog},
                                     {"Hardness", "", 0.0f, 1.0f, 0.8f, kLinear},
                                     {"Damping", "", 0.0f, 1.0f, 0.4f, kLinear}, // how firmly pressing chokes the body
                                     {"Speed", "m/s", 0.05f, 5.0f, 0.6f, kLog},  // fastest it closes or opens
                                     {"Position", "", 0.0f, 1.0f, 1.0f, kLinear},
                                     {"Width", "", 0.0f, 0.6f, 0.05f, kLinear},
                                     {"Cup", "", 0.0f, 1.0f, 0.0f, kLinear},
                                     {"Tilt", "mm", 0.0f, param::stop::kGapOutMm, 0.0f, kLinear}};
constexpr ParamInfo kScraperParams[] = {{"Drag", "", 0.0f, 1.0f, 0.0f, kLinear},
                                        {"Position", "", 0.0f, 1.0f, 0.5f, kLinear},
                                        {"Level", "", 0.0f, 1.0f, 0.5f, kLinear},
                                        {"Grain", "/s", 20.0f, 8000.0f, 1500.0f, kLog},
                                        {"Hardness", "", 0.0f, 1.0f, 0.5f, kLinear},
                                        {"Width", "", 0.0f, 0.6f, 0.05f, kLinear},
                                        {"Ridges", "", 0.0f, 1.0f, 0.0f, kLinear},
                                        {"Stickiness", "", 0.0f, 1.0f, 0.0f, kLinear},
                                        {"Lift", "", 0.0f, 1.0f, 0.0f, kLinear}};
constexpr ParamInfo kHeadParams[] = {{"Pitch", "Hz", 30.0f, 1200.0f, 110.0f, kLog},
                                     {"Decay", "s", 0.05f, 20.0f, 1.0f, kLog},
                                     {"High damping", "", 0.0f, 1.0f, 0.5f, kLinear},
                                     {"Weight", "g", 5.0f, 500.0f, 150.0f, kLog},
                                     {"Centre", "", 0.0f, 1.0f, 0.5f, kLinear},
                                     {"Overtones", "", 0.0f, 1.0f, 0.0f, kLinear},
                                     {"Tension", "st", 0.0f, 12.0f, 1.0f, kLinear},
                                     {"Glide", "ms", 5.0f, 500.0f, 60.0f, kLog}};
constexpr ParamInfo kBarParams[] = {{"Pitch", "Hz", 50.0f, 4000.0f, 261.63f, kLog},
                                    {"Decay", "s", 0.05f, 20.0f, 1.5f, kLog},
                                    {"High damping", "", 0.0f, 1.0f, 0.5f, kLinear},
                                    {"Weight", "g", 5.0f, 1000.0f, 150.0f, kLog},
                                    {"Centre", "", 0.0f, 1.0f, 0.5f, kLinear},
                                    {"Tuning", "", 0.0f, 1.0f, 1.0f, kLinear}};
constexpr ParamInfo kCymbalParams[] = {{"Pitch", "Hz", 100.0f, 3000.0f, 400.0f, kLog},
                                       {"Decay", "s", 0.05f, 30.0f, 4.0f, kLog},
                                       {"High damping", "", 0.0f, 1.0f, 0.2f, kLinear},
                                       {"Weight", "g", 20.0f, 3000.0f, 300.0f, kLog},
                                       {"Centre", "", 0.0f, 1.0f, 0.0f, kLinear}, // the bell
                                       {"Cascade", "", 0.0f, 1.0f, 0.0f, kLinear},
                                       {"Wander", "", 0.0f, 1.0f, 0.0f, kLinear},
                                       {"Wash decay", "ms", 1.0f, 1000.0f, 1000.0f, kLog}};
constexpr ParamInfo kTubeParams[] = {{"Pitch", "Hz", 30.0f, 4000.0f, 80.0f, kLog},
                                     {"Decay", "s", 0.01f, 5.0f, 0.3f, kLog},
                                     {"Overtones", "", 0.0f, 1.0f, 0.2f, kLinear},
                                     {"Shape", "", 0.0f, 1.0f, 0.0f, kLinear}, // 0 closed at one end .. 1 open
                                     {"Follow pitch", "", 0.0f, 1.0f, 0.0f, kLinear}};
constexpr ParamInfo kNoiseParams[] = {{"Attack", "ms", 0.1f, 200.0f, 0.3f, kLog},
                                      {"Decay", "ms", 1.0f, 5000.0f, 20.0f, kLog},
                                      {"Tone", "Hz", 100.0f, 16000.0f, 3000.0f, kLog},
                                      {"Focus", "", 0.0f, 1.0f, 0.2f, kLinear}};
constexpr ParamInfo kRattleParams[] = {{"Tone", "Hz", 500.0f, 16000.0f, 6000.0f, kLog},
                                       {"Focus", "", 0.0f, 1.0f, 0.1f, kLinear},
                                       {"Gap", "", 0.0f, 0.2f, 0.02f, kLinear}, // quieter than this: silent
                                       {"Release", "ms", 2.0f, 500.0f, 40.0f, kLog}};
constexpr ParamInfo kJinglesParams[] = {{"Tone", "Hz", 1500.0f, 12000.0f, 5500.0f, kLog},
                                        {"Ring", "ms", 20.0f, 3000.0f, 300.0f, kLog},
                                        {"Slots", "", 2.0f, 12.0f, 8.0f, kLinear, kWhole},
                                        {"Rows", "", 1.0f, 2.0f, 1.0f, kLinear, kWhole},
                                        {"Gap", "mm", 0.5f, 20.0f, 6.0f, kLog},
                                        {"Hand", "mm", -40.0f, 40.0f, 0.0f, kLinear}, // where the hand holds the frame
                                        {"Jolt", "m/s", 0.0f, 3.0f, 0.8f, kLinear},  // a hit throws the frame this fast
                                        {"Choke", "", 0.0f, 1.0f, 0.0f, kLinear}};
constexpr ParamInfo kSwingParams[] = {{"Rate", "Hz", 0.3f, 6.0f, 2.0f, kLog},
                                      {"Decay", "s", 0.2f, 20.0f, 5.0f, kLog},
                                      {"Kick", "deg", 0.0f, 25.0f, 8.0f, kLinear},
                                      {"Depth", "", 0.0f, 1.0f, 0.5f, kLinear},
                                      {"Position", "", 0.0f, 1.0f, 1.0f, kLinear},
                                      {"Hold", "", 0.0f, 1.0f, 0.0f, kLinear},
                                      {"Clash", "", 0.0f, 1.0f, 0.0f, kLinear, kWhole},
                                      {"Gap", "mm", 0.0f, param::stop::kGapOutMm, param::stop::kGapOutMm, kLinear},
                                      {"Radius", "cm", 5.0f, 40.0f, 20.0f, kLinear}};
constexpr ParamInfo kFilterParams[] = {{"Cutoff", "Hz", 20.0f, 18000.0f, 2000.0f, kLog},
                                       {"Resonance", "", 0.0f, 1.0f, 0.2f, kLinear},
                                       {"Shape", "", 0.0f, 1.0f, 0.0f, kLinear}}; // 0 low, 0.5 band, 1 high pass
constexpr ParamInfo kDriveParams[] = {{"Amount", "dB", 0.0f, 48.0f, 6.0f, kLinear}};
constexpr ParamInfo kOutputParams[] = {{"Level", "dB", -60.0f, 24.0f, -6.0f, kLinear},
                                       {"Pan", "", -1.0f, 1.0f, 0.0f, kLinear}};

// In the order of NodeType: name, settings, outputs, then inputs (trigger, contact, sound).
const NodeInfo kNodes[] = {
    {"Strike", {}, kStrikeOut},
    {"Finger", {}, kFingerOut},
    {"Resting Hand", {}, kRestingOut},
    {"Pressure", {}, kValueOut},
    {"Side Motion", {}, kValueOut},
    {"Pedal", kPedalParams, kPedalOut},
    {"Scrape", {}, kScrapeOut},
    {"Random", {}, kValueOut},
    {"LFO", kLfoParams, kValueOut},
    {"Envelope", kEnvelopeParams, kValueOut, true},
    {"Striker", kStrikerParams, kStrikerOut, true},
    {"Muting Hand", kHandParams, kContactOut},
    {"Force Input", kForceParams, kContactOut},
    {"Stop", kStopParams, kStopOut},
    {"Scraper", kScraperParams, kScraperOut},
    {"Head", kHeadParams, kHeadOut, false, true, true},
    {"Bar", kBarParams, kHeadOut, false, true, true},
    {"Cymbal", kCymbalParams, kCymbalOut, false, true, false},
    {"Tube", kTubeParams, kSoundOut, false, false, true},
    {"Noise", kNoiseParams, kSoundOut, true},
    {"Rattle", kRattleParams, kSoundOut, false, false, true},
    {"Jingles", kJinglesParams, kSoundOut, true, false, true},
    {"Swing", kSwingParams, kSwingOut, true, false, true},
    {"Filter", kFilterParams, kSoundOut, false, false, true},
    {"Drive", kDriveParams, kSoundOut, false, false, true},
    {"Output", kOutputParams, {}, false, false, true},
};
static_assert(std::size(kNodes) == static_cast<std::size_t>(NodeType::Count));

// True if `to` can be reached from `from` by following links other than Control links.
bool reaches(const SynthPatch& patch, std::uint16_t from, std::uint16_t to, int depth = 0) {
    if (from == to)
        return true;
    if (depth > kMaxPatchNodes)
        return false;
    return std::any_of(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
        return l.from == from && !isControlLink(patch, l) && reaches(patch, l.to, to, depth + 1);
    });
}

} // namespace

float ParamInfo::toValue(float normalised) const noexcept {
    const float n = std::clamp(normalised, 0.0f, 1.0f);
    const float value = logarithmic ? min * std::pow(max / min, n) : min + (max - min) * n;
    return whole ? std::round(value) : value;
}

float ParamInfo::toNormalised(float value) const noexcept {
    const float v = std::clamp(whole ? std::round(value) : value, min, max);
    return logarithmic ? std::log(v / min) / std::log(max / min) : (v - min) / (max - min);
}

const NodeInfo& nodeInfo(NodeType type) noexcept { return kNodes[static_cast<std::size_t>(type)]; }

bool isControlLink(const SynthPatch& patch, const PatchLink& link) noexcept {
    const PatchNode* from = patch.findNode(link.from);
    if (from == nullptr)
        return false;
    const auto outputs = nodeInfo(from->type).outputs;
    return link.fromOutput < outputs.size() && outputs[link.fromOutput].kind == PortKind::Control;
}

std::uint16_t SynthPatch::addNode(NodeType type, float x, float y) {
    if (nodes.size() >= kMaxPatchNodes)
        return 0;
    PatchNode node;
    node.id = 1;
    for (const PatchNode& n : nodes)
        node.id = std::max(node.id, static_cast<std::uint16_t>(n.id + 1));
    node.type = type;
    node.x = x;
    node.y = y;
    const auto params = nodeInfo(type).params;
    for (std::size_t i = 0; i < params.size(); ++i)
        node.params[i] = params[i].toNormalised(params[i].initial);
    nodes.push_back(node);
    return node.id;
}

void SynthPatch::removeNode(std::uint16_t id) {
    std::erase_if(nodes, [id](const PatchNode& n) { return n.id == id; });
    std::erase_if(links, [id](const PatchLink& l) { return l.from == id || l.to == id; });
}

PatchNode* SynthPatch::findNode(std::uint16_t id) noexcept {
    const auto it = std::find_if(nodes.begin(), nodes.end(), [id](const PatchNode& n) { return n.id == id; });
    return it != nodes.end() ? &*it : nullptr;
}

const PatchNode* SynthPatch::findNode(std::uint16_t id) const noexcept {
    return const_cast<SynthPatch*>(this)->findNode(id);
}

const PatchNode* SynthPatch::findType(NodeType type) const noexcept {
    const auto it = std::find_if(nodes.begin(), nodes.end(), [type](const PatchNode& n) { return n.type == type; });
    return it != nodes.end() ? &*it : nullptr;
}

void SynthPatch::set(std::uint16_t id, int param, float value) {
    PatchNode* node = findNode(id);
    if (node != nullptr && param >= 0 && param < static_cast<int>(nodeInfo(node->type).params.size()))
        node->params[static_cast<std::size_t>(param)] =
            nodeInfo(node->type).params[static_cast<std::size_t>(param)].toNormalised(value);
}

float SynthPatch::get(std::uint16_t id, int param) const {
    const PatchNode* node = findNode(id);
    if (node == nullptr || param < 0 || param >= static_cast<int>(nodeInfo(node->type).params.size()))
        return 0.0f;
    return nodeInfo(node->type).params[static_cast<std::size_t>(param)].toValue(
        node->params[static_cast<std::size_t>(param)]);
}

bool SynthPatch::connect(const PatchLink& link, std::string& error) {
    if (!canConnect(*this, link, error))
        return false;
    links.push_back(link);
    return true;
}

bool canConnect(const SynthPatch& patch, const PatchLink& link, std::string& error) {
    auto refuse = [&error](std::string why) {
        error = std::move(why);
        return false;
    };
    const PatchNode* from = patch.findNode(link.from);
    const PatchNode* to = patch.findNode(link.to);
    if (from == nullptr || to == nullptr)
        return refuse("There is no such node");
    const NodeInfo& source = nodeInfo(from->type);
    const NodeInfo& target = nodeInfo(to->type);
    if (link.fromOutput >= source.outputs.size())
        return refuse(std::string(source.name) + " has no such output");
    if (patch.links.size() >= kMaxPatchLinks)
        return refuse("The instrument has too many links");

    const PortKind kind = source.outputs[link.fromOutput].kind;
    switch (kind) {
    case PortKind::Trigger:
        if (!target.triggerIn)
            return refuse(std::string(target.name) + " can't be triggered by a hit");
        break;
    case PortKind::Control:
        if (link.toParam >= target.params.size())
            return refuse(std::string(target.name) + " has no such setting");
        break;
    case PortKind::Sound:
        if (!target.soundIn)
            return refuse(std::string(target.name) + " has no sound input");
        break;
    case PortKind::Contact:
        if (!target.contactIn)
            return refuse(std::string(source.name) + " can only touch a Head, Bar or Cymbal");
        if (std::any_of(patch.links.begin(), patch.links.end(),
                        [&](const PatchLink& l) { return l.from == link.from && l.fromOutput == link.fromOutput; }))
            return refuse(std::string(source.name) + " already touches something");
        if (std::count_if(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
                const PatchNode* n = patch.findNode(l.from);
                return l.to == link.to && n != nullptr && nodeInfo(n->type).outputs[l.fromOutput].kind == PortKind::Contact;
            }) >= kMaxContacts)
            return refuse("Too many things touch this " + std::string(target.name));
        break;
    }
    for (const PatchLink& l : patch.links)
        if (l.from == link.from && l.fromOutput == link.fromOutput && l.to == link.to &&
            (kind != PortKind::Control || l.toParam == link.toParam))
            return refuse("These are already linked");
    if (kind != PortKind::Control && reaches(patch, link.to, link.from))
        return refuse("Links can only form a circle through a Control link");
    return true;
}

} // namespace totem
