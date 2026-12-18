// The ready-made instruments. Their settings are starting points, chosen from the physics and
// meant to be changed by ear.

#include "totem/engine/synth/SynthPatch.h"

#include <cassert>

namespace totem {

namespace {

struct Builder {
    SynthPatch patch;

    std::uint16_t add(NodeType type, float x, float y) { return patch.addNode(type, x, y); }
    void link(std::uint16_t from, int output, std::uint16_t to, int toParam = 0, float amount = 1.0f) {
        std::string error;
        [[maybe_unused]] const bool ok = patch.connect(
            {from, static_cast<std::uint8_t>(output), to, static_cast<std::uint8_t>(toParam), amount}, error);
        assert(ok);
    }
};

} // namespace

SynthPatch makeHandDrum() {
    Builder b;
    b.patch.name = "Hand Drum";
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto resting = b.add(NodeType::RestingHand, 0.05f, 0.5f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.7f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.9f);
    const auto striker = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto hand = b.add(NodeType::MutingHand, 0.3f, 0.5f);
    const auto slap = b.add(NodeType::Noise, 0.3f, 0.05f);
    const auto head = b.add(NodeType::Head, 0.55f, 0.4f);
    const auto shell = b.add(NodeType::Tube, 0.75f, 0.6f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);

    auto& p = b.patch;
    p.set(striker, param::striker::Hardness, 0.68f);
    p.set(striker, param::striker::Weight, 7.0f); // what the skin feels of a hand
    p.set(striker, param::striker::Position, 0.0f); // all of it comes from the finger
    p.set(striker, param::striker::Width, 0.05f);
    p.set(striker, param::striker::Edge, 0.75f);
    p.set(striker, param::striker::Damping, 0.6f);
    p.set(striker, param::striker::Speed, 4.0f);
    p.set(slap, param::noise::Decay, 12.0f);
    p.set(slap, param::noise::Tone, 2500.0f);
    p.set(hand, param::hand::Position, 0.0f);
    p.set(head, param::body::Pitch, 160.0f);
    p.set(head, param::body::Decay, 0.9f);
    p.set(head, param::body::HighDamping, 0.35f);
    p.set(head, param::body::Weight, 150.0f);
    p.set(head, param::body::Tension, 1.5f);
    p.set(head, param::body::Glide, 60.0f);
    p.set(shell, param::tube::Pitch, 80.0f);
    p.set(shell, param::tube::Decay, 0.35f);

    b.link(strike, 0, striker);
    b.link(strike, 0, slap);
    b.link(finger, 0, striker, param::striker::Position);
    b.link(finger, 1, striker, param::striker::Width, 0.4f);     // flat hand: wider...
    b.link(finger, 1, striker, param::striker::Hardness, -0.25f); // ...and softer
    b.link(striker, 0, head);
    b.link(resting, 0, hand, param::hand::Position);
    b.link(resting, 1, hand, param::hand::Amount);
    b.link(hand, 0, head);
    b.link(pressure, 0, head, param::body::Pitch, 0.065f); // up to 4 semitones
    b.link(side, 0, head, param::body::Decay, 0.35f);
    b.link(side, 0, shell, param::tube::Decay, 0.25f);
    b.link(head, 0, output);
    b.link(head, 1, shell);
    b.link(shell, 0, output, 0, 2.0f);
    b.link(slap, 0, output, 0, 0.7f);
    return p;
}

SynthPatch makeMarimba() {
    Builder b;
    b.patch.name = "Marimba";
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto resting = b.add(NodeType::RestingHand, 0.05f, 0.5f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.8f);
    const auto mallet = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto hand = b.add(NodeType::MutingHand, 0.3f, 0.5f);
    const auto bar = b.add(NodeType::Bar, 0.55f, 0.4f);
    const auto tube = b.add(NodeType::Tube, 0.75f, 0.6f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);

    auto& p = b.patch;
    p.set(mallet, param::striker::Hardness, 0.6f);
    p.set(mallet, param::striker::Weight, 12.0f);
    p.set(mallet, param::striker::Position, 0.0f);
    p.set(mallet, param::striker::Width, 0.03f);
    p.set(mallet, param::striker::Damping, 0.25f);
    p.set(mallet, param::striker::Speed, 3.0f);
    p.set(hand, param::hand::Position, 0.0f);
    p.set(bar, param::body::Pitch, 261.63f);
    p.set(bar, param::body::Decay, 1.6f);
    p.set(bar, param::body::HighDamping, 0.4f);
    p.set(bar, param::body::Weight, 200.0f);
    p.set(bar, param::body::Overtones, 1.0f);
    p.set(tube, param::tube::Pitch, 261.63f);
    p.set(tube, param::tube::Decay, 0.25f);
    p.set(tube, param::tube::Overtones, 0.0f);
    p.set(tube, param::tube::FollowPitch, 1.0f);

    b.link(strike, 0, mallet);
    b.link(finger, 0, mallet, param::striker::Position);
    b.link(mallet, 0, bar);
    b.link(resting, 0, hand, param::hand::Position);
    b.link(resting, 1, hand, param::hand::Amount);
    b.link(hand, 0, bar);
    b.link(side, 0, bar, param::body::Decay, 0.3f);
    b.link(bar, 0, output);
    b.link(bar, 1, tube);
    b.link(tube, 0, output, 0, 0.12f);
    return p;
}

} // namespace totem
