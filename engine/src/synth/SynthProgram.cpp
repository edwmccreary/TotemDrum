#include "totem/engine/synth/SynthProgram.h"

#include "Nodes.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace totem {

namespace {
constexpr float kQuiet = 1e-5f; // -100 dB
constexpr double kQuietSeconds = 0.1;
constexpr float kViewRelease = 0.7f; // per view
} // namespace

SynthProgram::SynthProgram() = default;
SynthProgram::~SynthProgram() = default;

void SynthProgram::prepare(double sampleRate) noexcept {
    sampleRate_ = sampleRate;
    silence();
}

void SynthProgram::adopt(const SynthProgram& old) noexcept {
    for (const auto& node : nodes_)
        for (const auto& previous : old.nodes_)
            if (previous->id == node->id && previous->type == node->type)
                node->adopt(*previous);
    active_ = old.active_;
    struck_ = old.struck_;
    velocity_ = old.velocity_;
    quietSamples_ = old.quietSamples_;
    fadeGain_ = old.fadeGain_;
    fadeStep_ = old.fadeStep_;
}

void SynthProgram::strike(float velocity) noexcept {
    if (fadeStep_ > 0.0f)
        silence(); // being stopped: start afresh
    velocity_ = struck_ ? std::max(velocity_, velocity) : velocity;
    struck_ = true;
    active_ = true;
    quietSamples_ = 0;
}

void SynthProgram::wake() noexcept {
    if (fadeStep_ > 0.0f || nodes_.empty())
        return; // being stopped
    active_ = true;
    quietSamples_ = 0;
}

void SynthProgram::fadeOut(int samples) noexcept {
    if (active_)
        fadeStep_ = 1.0f / static_cast<float>(std::max(1, samples));
}

void SynthProgram::silence() noexcept {
    for (const auto& node : nodes_)
        node->silence();
    active_ = struck_ = false;
    quietSamples_ = 0;
    fadeGain_ = 1.0f;
    fadeStep_ = 0.0f;
}

void SynthProgram::render(const RenderParams& params, float* outL, float* outR, int numFrames) noexcept {
    const float* force = hasForceInput_ ? params.force : nullptr;
    if (force != nullptr && !active_)
        active_ = std::any_of(force, force + numFrames, [](float f) { return f != 0.0f; });

    for (int done = 0; done < numFrames && active_;) {
        synth::Context c;
        c.frames = std::min(numFrames - done, synth::kBlock);
        c.sampleRate = sampleRate_;
        c.pad = &params;
        c.force = force != nullptr ? force + done : nullptr;
        c.struck = std::exchange(struck_, false);
        c.velocity = velocity_;

        float peak = 0.0f;
        bool sounding = false;
        for (const auto& node : nodes_) {
            node->run(c);
            sounding |= node->sounding();
            float loudest = 0.0f;
            if (node->type == NodeType::Output) {
                auto& output = static_cast<synth::OutputNode&>(*node);
                output.mix(c, outL + done, outR + done, fadeGain_, fadeStep_);
                peak = std::max(peak, output.peak());
                loudest = output.peak();
            } else if (watched_) {
                const auto& heard = node->type == NodeType::Stop ? node->sound[1] : node->sound[0]; // its clash
                for (int i = 0; i < c.frames; ++i)
                    loudest = std::max(loudest, std::abs(heard[static_cast<std::size_t>(i)]));
            }
            if (watched_)
                node->loudest = std::max(node->loudest, loudest);
        }
        done += c.frames;

        if (fadeStep_ > 0.0f) {
            fadeGain_ -= fadeStep_ * static_cast<float>(c.frames);
            if (fadeGain_ <= 0.0f)
                silence();
        }
        quietSamples_ = peak < kQuiet && !sounding ? quietSamples_ + c.frames : 0;
        if (quietSamples_ > kQuietSeconds * sampleRate_)
            silence();
    }
}

void SynthProgram::fillView(InstrumentView& view) noexcept {
    view.nodeCount = 0;
    view.bodyCount = 0;
    view.jingles.id = 0;
    for (const auto& node : nodes_) {
        if (view.nodeCount == kMaxPatchNodes)
            break;
        NodeView& n = view.nodes[static_cast<std::size_t>(view.nodeCount++)];
        n.id = node->id;
        n.type = node->type;
        const std::size_t params = nodeInfo(node->type).params.size();
        for (std::size_t p = 0; p < kMaxNodeParams; ++p)
            n.params[p] = p < params ? node->normalisedSetting(static_cast<int>(p)) : 0.0f;
        n.control = node->control;
        n.level = node->loudest;
        node->loudest *= kViewRelease; // falls away gradually, so a drawing that skips a view still sees it
        n.strikes = node->strikes;
        n.velocity = node->strikeVelocity;
        n.touches = 0;
        n.hears = node->hears;
        n.touching = false;
        if (node->type == NodeType::Striker || node->type == NodeType::MutingHand || node->type == NodeType::ForceInput ||
            node->type == NodeType::Stop || node->type == NodeType::Scraper) {
            const auto& toucher = static_cast<const synth::Toucher&>(*node);
            n.touches = toucher.body != nullptr ? toucher.body->id : 0;
            n.touching = toucher.touching();
        }
        // The bodies in the order they were added to the patch (the first is the main one), not the
        // order they are calculated in: the first kMaxViewBodies of them.
        if (node->type == NodeType::Head || node->type == NodeType::Bar || node->type == NodeType::Cymbal) {
            int at = view.bodyCount;
            while (at > 0 && view.bodies[static_cast<std::size_t>(at - 1)].id > node->id)
                --at;
            if (at < kMaxViewBodies) {
                for (int i = std::min(view.bodyCount, kMaxViewBodies - 1); i > at; --i)
                    view.bodies[static_cast<std::size_t>(i)] = view.bodies[static_cast<std::size_t>(i - 1)];
                static_cast<const synth::ModalBody&>(*node).fillView(view.bodies[static_cast<std::size_t>(at)]);
                view.bodyCount = std::min(view.bodyCount + 1, kMaxViewBodies);
            }
        }
        if (node->type == NodeType::Jingles && view.jingles.id == 0)
            static_cast<synth::Jingles&>(*node).fillView(view.jingles);
    }
}

std::unique_ptr<SynthProgram> compilePatch(const SynthPatch& patch, std::string& error) {
    // Check the links one by one, as if they were being drawn.
    if (patch.nodes.size() > kMaxPatchNodes) {
        error = "The instrument has too many nodes";
        return nullptr;
    }
    SynthPatch checked;
    checked.nodes = patch.nodes;
    for (const PatchLink& link : patch.links)
        if (!checked.connect(link, error))
            return nullptr;

    // Put each node after the ones it depends on. Only a Control link can close a circle: when no
    // node has all it listens to placed, the first whose other links are all placed goes next, and
    // its Control links from nodes still to come read the value from the block before.
    std::vector<const PatchNode*> order;
    auto placed = [&order](std::uint16_t id) {
        return std::any_of(order.begin(), order.end(), [id](const PatchNode* n) { return n->id == id; });
    };
    auto ready = [&](const PatchNode& n, bool waitForControls) {
        return !placed(n.id) && std::all_of(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
                   return l.to != n.id || placed(l.from) || (!waitForControls && isControlLink(patch, l));
               });
    };
    // A node in a circle: one of the Control links it waits for comes from a node that listens to it.
    std::function<bool(std::uint16_t, std::uint16_t, int)> leadsTo = [&](std::uint16_t from, std::uint16_t to, int depth) {
        if (from == to)
            return true;
        return depth <= kMaxPatchNodes && std::any_of(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
                   return l.from == from && leadsTo(l.to, to, depth + 1);
               });
    };
    auto inCircle = [&](const PatchNode& n) {
        return std::any_of(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
            return l.to == n.id && !placed(l.from) && isControlLink(patch, l) && leadsTo(n.id, l.from, 0);
        });
    };
    while (order.size() < patch.nodes.size()) {
        const std::size_t before = order.size();
        for (const PatchNode& n : patch.nodes)
            if (ready(n, true))
                order.push_back(&n);
        if (order.size() == before) { // a circle: let one of its nodes go first
            const PatchNode* first = nullptr;
            for (const PatchNode& n : patch.nodes)
                if (ready(n, false) && (first == nullptr || inCircle(n))) {
                    first = &n;
                    if (inCircle(n))
                        break;
                }
            if (first != nullptr)
                order.push_back(first);
        }
        if (order.size() == before) {
            error = "Two nodes have the same number";
            return nullptr;
        }
    }

    std::unique_ptr<SynthProgram> program(new SynthProgram);
    for (const PatchNode* n : order) {
        program->nodes_.push_back(synth::makeNode(*n));
        program->hasForceInput_ |= n->type == NodeType::ForceInput;
        program->shaken_ |= n->type == NodeType::Jingles;
    }
    auto find = [&program](std::uint16_t id) -> synth::Node& {
        return **std::find_if(program->nodes_.begin(), program->nodes_.end(), [id](const auto& n) { return n->id == id; });
    };
    for (const PatchLink& l : patch.links) {
        synth::Node& from = find(l.from);
        synth::Node& to = find(l.to);
        const std::size_t port = l.fromOutput;
        switch (nodeInfo(from.type).outputs[port].kind) {
        case PortKind::Trigger: to.triggerAmount = std::clamp(l.amount, 0.0f, 1.0f); break;
        case PortKind::Control: to.controlLinks.push_back({&from.control[port], l.toParam, l.amount}); break;
        case PortKind::Sound:
            to.soundLinks.push_back({from.sound[port].data(), l.amount});
            if (to.hears == 0)
                to.hears = from.id;
            break;
        case PortKind::Contact:
            static_cast<synth::ModalBody&>(to).addToucher(&static_cast<synth::Toucher&>(from));
            break;
        }
    }
    return program;
}

} // namespace totem
