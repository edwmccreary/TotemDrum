#include "totem/engine/synth/SynthProgram.h"

#include "Nodes.h"

#include <algorithm>
#include <cmath>

namespace totem {

namespace {
constexpr float kQuiet = 1e-5f; // -100 dB
constexpr double kQuietSeconds = 0.1;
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
            if (node->type == NodeType::Output) {
                auto& output = static_cast<synth::OutputNode&>(*node);
                output.mix(c, outL + done, outR + done, fadeGain_, fadeStep_);
                peak = std::max(peak, output.peak());
            }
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

    // Put each node after the ones it depends on. There are no circles, so this always finishes.
    std::vector<const PatchNode*> order;
    auto placed = [&order](std::uint16_t id) {
        return std::any_of(order.begin(), order.end(), [id](const PatchNode* n) { return n->id == id; });
    };
    while (order.size() < patch.nodes.size()) {
        const std::size_t before = order.size();
        for (const PatchNode& n : patch.nodes)
            if (!placed(n.id) && std::all_of(patch.links.begin(), patch.links.end(), [&](const PatchLink& l) {
                    return l.to != n.id || placed(l.from);
                }))
                order.push_back(&n);
        if (order.size() == before) {
            error = "Two nodes have the same number";
            return nullptr;
        }
    }

    std::unique_ptr<SynthProgram> program(new SynthProgram);
    for (const PatchNode* n : order) {
        program->nodes_.push_back(synth::makeNode(*n));
        program->hasForceInput_ |= n->type == NodeType::ForceInput;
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
        case PortKind::Sound: to.soundLinks.push_back({from.sound[port].data(), l.amount}); break;
        case PortKind::Contact:
            static_cast<synth::ModalBody&>(to).addToucher(&static_cast<synth::Toucher&>(from));
            break;
        }
    }
    return program;
}

} // namespace totem
