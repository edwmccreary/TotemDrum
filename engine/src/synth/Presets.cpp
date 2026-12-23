// The ready-made instruments. Their settings are starting points, chosen from the physics and
// meant to be changed by ear.

#include "totem/engine/synth/SynthPatch.h"

#include <cassert>

namespace totem {

namespace {

// A cymbal's Tone (its low modes, which ring as notes) goes to an Output of its own, this many dB
// below the rest: half as loud as it was heard before it had one.
constexpr float kToneLevel = -6.0f;

struct Builder {
    SynthPatch patch;

    std::uint16_t add(NodeType type, float x, float y) { return patch.addNode(type, x, y); }
    void link(std::uint16_t from, int output, std::uint16_t to, int toParam = 0, float amount = 1.0f) {
        std::string error;
        [[maybe_unused]] const bool ok = patch.connect(
            {from, static_cast<std::uint8_t>(output), to, static_cast<std::uint8_t>(toParam), amount}, error);
        assert(ok);
    }

    // What dragging a finger over this instrument's surface is like (see param::scraper).
    struct Scraping {
        float level, grain, hardness, width, ridges = 0.0f;
        float stickiness = 0.0f; // stick-slip
    };
    // A Scrape node, for links, and a Scraper on `body` that it drags. Returns the Scrape node; the
    // Scraper is the next one.
    std::uint16_t scrape(std::uint16_t body, const Scraping& s, float x = 0.3f, float y = 0.95f) {
        const auto finger = add(NodeType::Scrape, 0.05f, 1.0f);
        const auto scraper = add(NodeType::Scraper, x, y);
        patch.set(scraper, param::scraper::Stickiness, s.stickiness);
        patch.set(scraper, param::scraper::Position, 0.0f); // all of it comes from the finger
        patch.set(scraper, param::scraper::Level, s.level);
        patch.set(scraper, param::scraper::Grain, s.grain);
        patch.set(scraper, param::scraper::Hardness, s.hardness);
        patch.set(scraper, param::scraper::Width, s.width);
        patch.set(scraper, param::scraper::Ridges, s.ridges);
        link(finger, 0, scraper, param::scraper::Drag);
        link(finger, 1, scraper, param::scraper::Position);
        link(scraper, 0, body);
        return finger;
    }

    // A stick (or beater) in a hand that stays down near the head while a finger is on the strip:
    // there it bounces (see param::striker), pressing the pad pushes it down, and dragged it hops
    // along with a loose grip and scrapes with a firm one. `scrape` is what scrape() returned: the
    // stick's Scraper scrapes only while the stick touches.
    void stickInHand(std::uint16_t stick, float grip, std::uint16_t finger, std::uint16_t pressure, std::uint16_t scrape) {
        patch.set(stick, param::striker::Grip, grip);
        link(finger, 2, stick, param::striker::Hand);
        link(pressure, 0, stick, param::striker::Press);
        link(scrape, 0, stick, param::striker::Drag);
        link(stick, 1, scrape + 1, param::scraper::Lift);
    }
};

// How firmly the stick instruments hold their sticks: 0.6 lets a hit with the finger left down
// bounce a couple of times, quickly dying away, and dragged it stays down and scrapes; lower for
// more bounce (and hops when dragged), higher for a dead stroke.
constexpr float kStickGrip = 0.6f;
constexpr float kBeaterGrip = 0.7f; // a foot on a pedal: a little firmer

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
    // A fingertip on goatskin; dragged slowly, a moist thumb catches and moans.
    b.scrape(head, {.level = 0.5f, .grain = 1200.0f, .hardness = 0.4f, .width = 0.05f, .stickiness = 0.3f});
    return p;
}

// Tabla, right hand. The black patch of paste (syahi) in the middle loads the skin so that its
// overtones fall on whole multiples of the pitch (Overtones 1): it sounds like a note. The strokes
// come from where the finger strikes and where the other fingers rest:
//   Na   at the rim, a finger resting between rim and patch
//   Tin  on the open skin, a finger resting there
//   Tun  on the patch, nothing resting: the lowest mode rings
//   Te   on the patch, the hand staying down (a resting finger)
SynthPatch makeTablaDayan() {
    Builder b;
    b.patch.name = "Tabla Dayan";
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto resting = b.add(NodeType::RestingHand, 0.05f, 0.5f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.7f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.9f);
    const auto striker = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto hand = b.add(NodeType::MutingHand, 0.3f, 0.5f);
    const auto click = b.add(NodeType::Noise, 0.3f, 0.05f);
    const auto head = b.add(NodeType::Head, 0.55f, 0.4f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);

    auto& p = b.patch;
    p.set(striker, param::striker::Hardness, 0.75f); // one finger, quick
    p.set(striker, param::striker::Weight, 4.0f);
    p.set(striker, param::striker::Position, 0.0f);
    p.set(striker, param::striker::Width, 0.03f);
    p.set(striker, param::striker::Edge, 0.6f);
    p.set(striker, param::striker::Damping, 0.5f);
    p.set(striker, param::striker::Speed, 4.0f);
    p.set(click, param::noise::Decay, 5.0f);
    p.set(click, param::noise::Tone, 4500.0f);
    p.set(hand, param::hand::Position, 0.0f);
    p.set(hand, param::hand::Width, 0.08f); // one fingertip
    p.set(head, param::body::Pitch, 293.66f); // D4; tabla are tuned to the singer's Sa
    p.set(head, param::body::Decay, 1.5f);
    p.set(head, param::body::HighDamping, 0.55f);
    p.set(head, param::body::Weight, 50.0f);
    p.set(head, param::body::Overtones, 1.0f);
    p.set(head, param::body::Tension, 0.4f);
    p.set(head, param::body::Glide, 40.0f);

    b.link(strike, 0, striker);
    b.link(strike, 0, click);
    b.link(finger, 0, striker, param::striker::Position);
    b.link(finger, 1, striker, param::striker::Width, 0.3f);
    b.link(finger, 1, striker, param::striker::Hardness, -0.2f);
    b.link(striker, 0, head);
    b.link(resting, 0, hand, param::hand::Position);
    b.link(resting, 1, hand, param::hand::Amount);
    b.link(hand, 0, head);
    b.link(pressure, 0, head, param::body::Pitch, 0.02f); // about a semitone
    b.link(side, 0, head, param::body::Decay, 0.3f);
    b.link(head, 0, output);
    b.link(click, 0, output, 0, 0.25f);
    b.scrape(head, {.level = 0.35f, .grain = 1800.0f, .hardness = 0.45f, .width = 0.03f, .stickiness = 0.15f});
    return p;
}

// Tabla, left hand: a large skin on a metal bowl, with the patch off to one side. Pressing the
// heel of the hand into the skin raises the pitch while it rings (Pressure); a hard Ge also
// starts sharp and falls (Tension). A flat slap with the hand staying down is Ke.
SynthPatch makeTablaBayan() {
    Builder b;
    b.patch.name = "Tabla Bayan";
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto resting = b.add(NodeType::RestingHand, 0.05f, 0.5f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.7f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.9f);
    const auto striker = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto hand = b.add(NodeType::MutingHand, 0.3f, 0.5f);
    const auto slap = b.add(NodeType::Noise, 0.3f, 0.05f);
    const auto head = b.add(NodeType::Head, 0.55f, 0.4f);
    const auto bowl = b.add(NodeType::Tube, 0.75f, 0.6f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);

    auto& p = b.patch;
    p.set(striker, param::striker::Hardness, 0.55f);
    p.set(striker, param::striker::Weight, 9.0f);
    p.set(striker, param::striker::Position, 0.0f);
    p.set(striker, param::striker::Width, 0.08f);
    p.set(striker, param::striker::Edge, 0.5f);
    p.set(striker, param::striker::Damping, 0.5f);
    p.set(striker, param::striker::Speed, 4.0f);
    p.set(slap, param::noise::Decay, 15.0f);
    p.set(slap, param::noise::Tone, 1500.0f);
    p.set(hand, param::hand::Position, 0.0f);
    p.set(hand, param::hand::Width, 0.3f); // the flat of the hand
    p.set(head, param::body::Pitch, 98.0f);
    p.set(head, param::body::Decay, 2.0f);
    p.set(head, param::body::HighDamping, 0.5f);
    p.set(head, param::body::Weight, 120.0f);
    p.set(head, param::body::Overtones, 0.6f); // the patch is off centre: only partly harmonic
    p.set(head, param::body::Tension, 2.5f);
    p.set(head, param::body::Glide, 120.0f);
    p.set(bowl, param::tube::Pitch, 70.0f);
    p.set(bowl, param::tube::Decay, 0.4f);
    p.set(output, param::output::Level, -9.0f);

    b.link(strike, 0, striker);
    b.link(strike, 0, slap);
    b.link(finger, 0, striker, param::striker::Position);
    b.link(finger, 1, striker, param::striker::Width, 0.4f);
    b.link(finger, 1, striker, param::striker::Hardness, -0.2f);
    b.link(striker, 0, head);
    b.link(resting, 0, hand, param::hand::Position);
    b.link(resting, 1, hand, param::hand::Amount);
    b.link(hand, 0, head);
    b.link(pressure, 0, head, param::body::Pitch, 0.11f); // up to 7 semitones
    b.link(side, 0, head, param::body::Decay, 0.3f);
    b.link(head, 0, output);
    b.link(head, 1, bowl);
    b.link(bowl, 0, output, 0, 1.5f);
    b.link(slap, 0, output, 0, 0.3f);
    // The heel of the hand slid across the skin presses it and bends the pitch up, as the
    // player's gliding Ghe does: about 3 semitones at the fastest (set the link to 0 for none).
    const auto heel = b.scrape(head, {.level = 0.35f, .grain = 1000.0f, .hardness = 0.35f, .width = 0.1f, .stickiness = 0.4f});
    b.link(heel, 0, head, param::body::Pitch, 0.047f);
    return p;
}

// Snare drum: a stick on the top skin; the wires under the bottom skin rattle while the drum
// rings (Rattle, fed by the skin's sound). Towards the rim it gets brighter, as a rim shot.
SynthPatch makeSnare() {
    Builder b;
    b.patch.name = "Snare";
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto resting = b.add(NodeType::RestingHand, 0.05f, 0.5f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.65f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.8f);
    const auto stick = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto hand = b.add(NodeType::MutingHand, 0.3f, 0.5f);
    const auto head = b.add(NodeType::Head, 0.55f, 0.4f);
    const auto shell = b.add(NodeType::Tube, 0.75f, 0.6f);
    const auto wires = b.add(NodeType::Rattle, 0.75f, 0.2f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);

    auto& p = b.patch;
    p.set(stick, param::striker::Hardness, 0.9f);
    p.set(stick, param::striker::Weight, 14.0f);
    p.set(stick, param::striker::Position, 0.0f);
    p.set(stick, param::striker::Width, 0.02f);
    p.set(stick, param::striker::Edge, 0.4f);
    p.set(stick, param::striker::Damping, 0.2f);
    p.set(stick, param::striker::Speed, 5.0f);
    p.set(hand, param::hand::Position, 0.0f);
    p.set(head, param::body::Pitch, 190.0f);
    p.set(head, param::body::Decay, 0.45f);
    p.set(head, param::body::HighDamping, 0.3f);
    p.set(head, param::body::Weight, 100.0f);
    p.set(head, param::body::Tension, 0.8f);
    p.set(head, param::body::Glide, 30.0f);
    p.set(shell, param::tube::Pitch, 330.0f);
    p.set(shell, param::tube::Decay, 0.12f);
    p.set(wires, param::rattle::Tone, 7000.0f);
    p.set(wires, param::rattle::Focus, 0.15f);
    p.set(wires, param::rattle::Gap, 0.01f);
    p.set(wires, param::rattle::Release, 30.0f);
    p.set(output, param::output::Level, -12.0f);

    b.link(strike, 0, stick);
    b.link(finger, 0, stick, param::striker::Position);
    b.link(stick, 0, head);
    b.link(resting, 0, hand, param::hand::Position);
    b.link(resting, 1, hand, param::hand::Amount);
    b.link(hand, 0, head);
    b.link(side, 0, head, param::body::Decay, 0.3f);
    b.link(head, 0, output);
    b.link(head, 1, shell);
    b.link(head, 0, wires);
    b.link(shell, 0, output, 0, 1.0f);
    b.link(wires, 0, output, 0, 1.5f);
    // A brush swept over the coated head: a fine hiss, and the wires answer it.
    const auto brush = b.scrape(head, {.level = 0.7f, .grain = 4000.0f, .hardness = 0.75f, .width = 0.08f});
    b.stickInHand(stick, kStickGrip, finger, pressure, brush);
    return p;
}

// Kick drum: a felt beater on a pedal swings into the batter head; the air in the shell carries
// the push to the front head. The strip runs from dead centre (bottom: deepest, fattest) out
// towards the rim (top: more overtones and attack). Pressing the pad buries the beater: it stays
// against the head and chokes it, as a drummer leaving the beater down does.
//   Tension    a hard hit stretches the big, slack head: it starts sharp and falls in pitch
//   Shell      the air inside rings at its own few hundred Hz: the drum's "box"
//   Front head moved by the air. Rock: a port hole lets the air out, so it hardly moves and the
//              shell rings short; jazz: whole, it rings along with the batter head
//   Pillow     rock: lies against the batter head near the rim and shortens the ring
//   Click      the beater's hard face on the head: a short burst of high noise
namespace {
struct KickSize {
    const char* name;
    float pitch, decay, highDamping, grams, tension, glide;      // batter head
    float beaterHardness, beaterGrams, beaterSpeed;              // beater
    float shellPitch, shellDecay, shellShape, shellLevel;        // the air inside (Shape 1 = ported)
    float frontPitch, frontDecay, frontGrams, frontDrive, frontLevel;
    float pillow;                                                // 0 = none
    float clickTone, clickLevel;
    float level;                                                 // dB
};

SynthPatch makeKick(const KickSize& k) {
    Builder b;
    b.patch.name = k.name;
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.5f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.8f);
    const auto beater = b.add(NodeType::Striker, 0.3f, 0.15f);
    const auto click = b.add(NodeType::Noise, 0.3f, 0.02f);
    const auto buried = b.add(NodeType::MutingHand, 0.3f, 0.4f);
    const auto head = b.add(NodeType::Head, 0.5f, 0.35f);
    const auto shell = b.add(NodeType::Tube, 0.7f, 0.6f);
    const auto front = b.add(NodeType::Head, 0.75f, 0.3f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);

    auto& p = b.patch;
    p.set(beater, param::striker::Hardness, k.beaterHardness);
    p.set(beater, param::striker::Weight, k.beaterGrams); // the felt and what the pedal adds to it
    p.set(beater, param::striker::Position, 0.0f);        // all of it comes from the finger
    p.set(beater, param::striker::Width, 0.18f);          // a 2 1/2" face on a 22" head
    p.set(beater, param::striker::Edge, 0.0f);
    p.set(beater, param::striker::Damping, 0.3f);
    p.set(beater, param::striker::Speed, k.beaterSpeed);
    p.set(click, param::noise::Attack, 0.2f);
    p.set(click, param::noise::Decay, 4.0f);
    p.set(click, param::noise::Tone, k.clickTone);
    p.set(click, param::noise::Focus, 0.35f);
    p.set(buried, param::hand::Position, 0.0f);
    p.set(buried, param::hand::Amount, 0.0f);
    p.set(buried, param::hand::Width, 0.18f);
    p.set(head, param::body::Pitch, k.pitch);
    p.set(head, param::body::Decay, k.decay);
    p.set(head, param::body::HighDamping, k.highDamping);
    p.set(head, param::body::Weight, k.grams);
    p.set(head, param::body::Centre, 0.0f); // the strip runs from the centre out
    p.set(head, param::body::Tension, k.tension);
    p.set(head, param::body::Glide, k.glide);
    p.set(shell, param::tube::Pitch, k.shellPitch);
    p.set(shell, param::tube::Decay, k.shellDecay);
    p.set(shell, param::tube::Overtones, 0.3f);
    p.set(shell, param::tube::Shape, k.shellShape);
    p.set(front, param::body::Pitch, k.frontPitch);
    p.set(front, param::body::Decay, k.frontDecay);
    p.set(front, param::body::HighDamping, 0.5f);
    p.set(front, param::body::Weight, k.frontGrams);
    p.set(front, param::body::Centre, 0.0f);
    p.set(front, param::body::Tension, 0.0f);
    p.set(output, param::output::Level, k.level);

    b.link(strike, 0, beater);
    b.link(strike, 0, click);
    b.link(finger, 0, beater, param::striker::Position);
    b.link(beater, 0, head);
    b.link(finger, 0, buried, param::hand::Position); // the beater stays where it struck...
    b.link(pressure, 0, buried, param::hand::Amount);  // ...as firmly as the pad is pressed
    b.link(buried, 0, head);
    if (k.pillow > 0.0f) {
        const auto pillow = b.add(NodeType::MutingHand, 0.3f, 0.6f);
        p.set(pillow, param::hand::Position, 1.0f); // against the head near the rim
        p.set(pillow, param::hand::Amount, k.pillow);
        p.set(pillow, param::hand::Width, 0.45f);
        b.link(pillow, 0, head);
    }
    b.link(side, 0, head, param::body::Decay, 0.35f);
    b.link(head, 0, output);
    b.link(head, 1, shell);
    b.link(head, 1, front, 0, k.frontDrive);
    b.link(shell, 0, output, 0, k.shellLevel);
    b.link(front, 0, output, 0, k.frontLevel);
    b.link(click, 0, output, 0, k.clickLevel);
    const auto felt = b.scrape(head, {.level = 0.15f, .grain = 600.0f, .hardness = 0.2f, .width = 0.18f}); // the felt, dragged: hardly anything
    // The foot staying on the pedal: a relaxed one lets the beater bounce, pressing buries it.
    b.stickInHand(beater, kBeaterGrip, finger, pressure, felt);
    return p;
}
} // namespace

SynthPatch makeRockKick() {
    return makeKick({.name = "Rock Kick",
                     .pitch = 55.0f, .decay = 0.5f, .highDamping = 0.5f, .grams = 120.0f, .tension = 4.0f, .glide = 50.0f,
                     .beaterHardness = 0.6f, .beaterGrams = 60.0f, .beaterSpeed = 4.0f,
                     .shellPitch = 370.0f, .shellDecay = 0.06f, .shellShape = 1.0f, .shellLevel = 0.5f,
                     .frontPitch = 60.0f, .frontDecay = 0.15f, .frontGrams = 100.0f, .frontDrive = 0.3f, .frontLevel = 0.5f,
                     .pillow = 0.5f,
                     .clickTone = 3500.0f, .clickLevel = 0.5f,
                     .level = -14.0f});
}

SynthPatch makeJazzKick() {
    return makeKick({.name = "Jazz Kick",
                     .pitch = 80.0f, .decay = 1.2f, .highDamping = 0.35f, .grams = 60.0f, .tension = 2.0f, .glide = 80.0f,
                     .beaterHardness = 0.4f, .beaterGrams = 50.0f, .beaterSpeed = 3.5f,
                     .shellPitch = 470.0f, .shellDecay = 0.2f, .shellShape = 0.0f, .shellLevel = 0.5f,
                     .frontPitch = 85.0f, .frontDecay = 1.0f, .frontGrams = 60.0f, .frontDrive = 0.1f, .frontLevel = 0.25f,
                     .pillow = 0.0f,
                     .clickTone = 2500.0f, .clickLevel = 1.2f,
                     .level = -19.0f});
}

// Tambourine: a 10" frame with pairs of jingles in slots round it, held in one hand.
//   Side motion  moves the hand along the frame's axis: shaking it throws the jingles about
//   Strike       the other hand hits it: the skin's thump (headed) or the frame's knock
//                (headless), and the frame is jolted, so the jingles crash
//   Strip        where the hand lands: bottom = the middle (deeper; the skin gives, so the frame
//                is jolted less and fewer jingles sound), top = by the rim (brighter, more jingle)
//   Pressure     fingers grab the jingles: they ring shorter and hardly move
namespace {
struct TambourineKind {
    const char* name;
    bool head;
    int rows;
    float tone, ring, gap; // jingles
    float jolt, joltRim;   // m/s the frame is thrown at the centre, and at the rim
    float bodyLevel;       // the skin or the frame against the jingles
    float level;           // dB
};

SynthPatch makeTambourine(const TambourineKind& k) {
    Builder b;
    b.patch.name = k.name;
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.5f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.7f);
    const auto hand = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto body = b.add(k.head ? NodeType::Head : NodeType::Bar, 0.55f, 0.25f);
    const auto jingles = b.add(NodeType::Jingles, 0.55f, 0.6f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);

    auto& p = b.patch;
    p.set(hand, param::striker::Hardness, k.head ? 0.6f : 0.7f); // palm and knuckles
    p.set(hand, param::striker::Weight, 10.0f);
    p.set(hand, param::striker::Position, 0.0f); // all of it comes from the finger
    p.set(hand, param::striker::Width, k.head ? 0.12f : 0.05f);
    p.set(hand, param::striker::Edge, 0.4f);   // harder at the rim
    p.set(hand, param::striker::Damping, 0.6f);
    p.set(hand, param::striker::Speed, 4.0f);
    if (k.head) { // a thin skin on a shallow open frame: a short, papery thump
        p.set(body, param::body::Pitch, 240.0f);
        p.set(body, param::body::Decay, 0.25f);
        p.set(body, param::body::HighDamping, 0.45f);
        p.set(body, param::body::Weight, 20.0f);
        p.set(body, param::body::Tension, 1.0f);
        p.set(body, param::body::Glide, 30.0f);
    } else { // the frame itself, a plastic ring: a short knock
        p.set(body, param::body::Pitch, 650.0f);
        p.set(body, param::body::Decay, 0.06f);
        p.set(body, param::body::HighDamping, 0.6f);
        p.set(body, param::body::Weight, 80.0f);
        p.set(body, param::body::Overtones, 0.0f); // Tuning: a plain bar's overtones
    }
    p.set(body, param::body::Centre, 0.0f); // the strip runs from the middle out
    p.set(jingles, param::jingles::Tone, k.tone);
    p.set(jingles, param::jingles::Ring, k.ring);
    p.set(jingles, param::jingles::Slots, 8.0f);
    p.set(jingles, param::jingles::Rows, static_cast<float>(k.rows));
    p.set(jingles, param::jingles::Gap, k.gap);
    p.set(jingles, param::jingles::Hand, 0.0f);
    p.set(jingles, param::jingles::Jolt, k.jolt);
    p.set(jingles, param::jingles::Choke, 0.0f);
    p.set(output, param::output::Level, k.level);

    const ParamInfo& jolt = nodeInfo(NodeType::Jingles).params[param::jingles::Jolt];
    b.link(strike, 0, hand);
    b.link(strike, 0, jingles);
    b.link(finger, 0, hand, param::striker::Position);
    b.link(finger, 0, jingles, param::jingles::Jolt, jolt.toNormalised(k.joltRim) - jolt.toNormalised(k.jolt));
    b.link(pressure, 0, jingles, param::jingles::Choke);
    b.link(side, 0, jingles, param::jingles::Hand, 0.5f); // the whole travel: 40 mm each way
    b.link(hand, 0, body);
    b.link(body, 0, output, 0, k.bodyLevel);
    b.link(jingles, 0, output);
    // The thumb roll: a thumb pushed over the skin sticks and slips, and every slip jerks the frame,
    // so the jingles keep rattling. Headless: a fingernail over the moulded plastic ring, coarser,
    // a little ridged, catching less.
    const auto thumb = k.head ? b.scrape(body, {.level = 0.4f, .grain = 1500.0f, .hardness = 0.0f, .width = 0.05f, .stickiness = 0.6f})
                              : b.scrape(body, {.level = 0.3f, .grain = 800.0f, .hardness = 0.7f, .width = 0.03f, .ridges = 0.3f,
                                                .stickiness = 0.2f});
    b.link(static_cast<std::uint16_t>(thumb + 1), 1, jingles); // the Scraper's Slip shakes the frame
    return p;
}
} // namespace

SynthPatch makeTambourine() {
    return makeTambourine({.name = "Tambourine", .head = true, .rows = 1, .tone = 5000.0f, .ring = 300.0f, .gap = 6.0f,
                           .jolt = 0.4f, .joltRim = 1.6f, .bodyLevel = 1.0f, .level = -13.0f});
}

SynthPatch makeTambourineDouble() {
    return makeTambourine({.name = "Tambourine Double", .head = true, .rows = 2, .tone = 5000.0f, .ring = 300.0f, .gap = 6.0f,
                           .jolt = 0.4f, .joltRim = 1.6f, .bodyLevel = 1.0f, .level = -15.0f});
}

SynthPatch makeTambourineHeadless() { // steel jingles: brighter, they ring longer
    return makeTambourine({.name = "Headless Tambourine", .head = false, .rows = 1, .tone = 6500.0f, .ring = 450.0f, .gap = 6.0f,
                           .jolt = 0.7f, .joltRim = 1.6f, .bodyLevel = 0.4f, .level = -13.0f});
}

SynthPatch makeTambourineHeadlessDouble() {
    return makeTambourine({.name = "Headless Double", .head = false, .rows = 2, .tone = 6500.0f, .ring = 450.0f, .gap = 6.0f,
                           .jolt = 0.7f, .joltRim = 1.6f, .bodyLevel = 0.4f, .level = -15.0f});
}

// Hi-hat: two cymbals on a rod, the top one moved by a pedal. The foot rests on the pedal, holding
// the hat closed. The lowest third of the strip lifts the foot (DrumMachine sends the finger there
// as Pedal, and the rest of the strip as the hat): the finger at the bottom of the third barely
// lifts it, a little higher the cymbals just touch, at the top it is open. Let go, the foot drops
// back and the hat closes. The bottom cymbal is the Stop:
//   open         the top cymbal rings freely, its shimmer is the Rattle "wash"
//   half open    the cymbals beat against each other: the Stop's clash, made into sizzle
//   closed       pressed together: a short "tsk"
//   pedal down   the cymbals clap together: the "chick", as loud as the foot is quick
// As they come together, the air between them cups the sound (the Stop's Cup): darker, shorter and
// boxier, the lows fuller.
// A hit rocks the top cymbal a little on its clutch (Swing), the more the nearer the edge: its sound
// swells a little as it leans towards you and away. The clutch holds it between felts on the rod,
// so unlike a crash on its stand it hardly tilts, rocks quickly and soon stops; closed, it is held.
// With the Swing's Clash on, a half open hat's rim comes down on the bottom cymbal on one side and
// bounces off (the Swing's Drop moves the Stop's Tilt, its Gap the Swing's: a circle, through those
// Control links); off, as here, it never reaches it.
// Strikes run from the bell (the bottom of the hat's part of the strip) to the edge (the top).
// So it is not a bell: the low modes leak their energy into the high ones as noise (Cascade), and
// the high modes die quickly (Wash decay), so that noise blends instead of ringing as tones.
SynthPatch makeHiHat() {
    Builder b;
    b.patch.name = "Hi-Hat";
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto resting = b.add(NodeType::RestingHand, 0.05f, 0.5f);
    const auto pedal = b.add(NodeType::Pedal, 0.05f, 0.7f);
    const auto side = b.add(NodeType::Side, 0.05f, 0.9f);
    const auto stick = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.6f);
    const auto hand = b.add(NodeType::MutingHand, 0.3f, 0.45f);
    const auto bottom = b.add(NodeType::Stop, 0.3f, 0.7f);
    const auto top = b.add(NodeType::Cymbal, 0.55f, 0.4f);
    const auto wash = b.add(NodeType::Rattle, 0.75f, 0.25f);
    const auto sizzle = b.add(NodeType::Rattle, 0.75f, 0.75f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);
    const auto tone = b.add(NodeType::Output, 0.95f, 0.7f); // the cymbal's Tone, on its own level
    const auto swing = b.add(NodeType::Swing, 0.85f, 0.55f);

    auto& p = b.patch;
    p.set(stick, param::striker::Hardness, 0.85f);
    p.set(stick, param::striker::Weight, 10.0f);
    p.set(stick, param::striker::Position, 0.0f);
    p.set(stick, param::striker::Width, 0.02f);
    p.set(stick, param::striker::Edge, 0.3f); // the shoulder of the stick on the edge
    p.set(stick, param::striker::Damping, 0.15f);
    p.set(stick, param::striker::Speed, 4.0f);
    p.set(hand, param::hand::Position, 0.0f);
    p.set(top, param::body::Pitch, 420.0f);
    p.set(top, param::body::Decay, 5.0f);
    p.set(top, param::body::HighDamping, 0.3f);
    p.set(top, param::body::Weight, 250.0f);
    p.set(top, param::body::Centre, 0.0f);
    p.set(top, param::cymbal::Cascade, 0.22f); // over the whole tail
    p.set(top, param::cymbal::WashDecay, 20.0f);
    p.set(pedal, param::pedal::Drop, 0.12f); // a relaxed foot falling back
    p.set(bottom, param::stop::Gap, 12.0f); // a real hi-hat opens 10-15 mm
    p.set(bottom, param::stop::Hardness, 0.8f);
    p.set(bottom, param::stop::Damping, 0.35f);
    p.set(bottom, param::stop::Speed, 1.2f); // a quick foot
    p.set(bottom, param::stop::Position, 1.0f);
    p.set(bottom, param::stop::Cup, 0.5f);
    p.set(bottom, param::stop::Tilt, 0.0f); // all of it comes from the swing
    // Held between the clutch's felts: under a degree at the edge, rocking six times a second,
    // still in about half a second.
    p.set(swing, param::swing::Rate, 6.0f);
    p.set(swing, param::swing::Decay, 0.5f);
    p.set(swing, param::swing::Kick, 0.8f);
    p.set(swing, param::swing::Depth, 0.3f);
    p.set(swing, param::swing::Position, 0.0f); // all of it comes from the finger
    p.set(swing, param::swing::Clash, 0.0f);
    p.set(swing, param::swing::Gap, 0.0f); // all of it comes from the bottom cymbal
    p.set(swing, param::swing::Radius, 17.8f); // 14"
    p.set(wash, param::rattle::Tone, 9000.0f);
    p.set(wash, param::rattle::Focus, 0.1f);
    p.set(wash, param::rattle::Gap, 0.0f);
    p.set(wash, param::rattle::Release, 15.0f);
    p.set(sizzle, param::rattle::Tone, 6500.0f);
    p.set(sizzle, param::rattle::Focus, 0.2f);
    p.set(sizzle, param::rattle::Gap, 0.0f);
    p.set(sizzle, param::rattle::Release, 6.0f);
    p.set(output, param::output::Level, 0.0f);
    p.set(tone, param::output::Level, kToneLevel);

    b.link(strike, 0, stick);
    b.link(finger, 0, stick, param::striker::Position);
    b.link(stick, 0, top);
    b.link(resting, 0, hand, param::hand::Position);
    b.link(resting, 1, hand, param::hand::Amount);
    b.link(hand, 0, top);
    b.link(pedal, 0, bottom, param::stop::Open, -1.0f);
    b.link(bottom, 0, top);
    b.link(side, 0, top, param::body::Decay, 0.3f);
    b.link(top, 0, swing);
    b.link(top, 1, tone);
    b.link(top, 0, wash);
    b.link(bottom, 1, sizzle);
    b.link(wash, 0, swing);
    b.link(swing, 0, output);
    b.link(strike, 0, swing);
    b.link(finger, 0, swing, param::swing::Position);
    b.link(bottom, 2, swing, param::swing::Gap);   // what it rocks onto...
    b.link(swing, 2, bottom, param::stop::Tilt);   // ...and how far its rim comes down on it
    b.link(sizzle, 0, output, 0, 0.0075f); // the clash is in newtons; as quiet as the cymbal is made
    // The stick's tip dragged over the lathed grooves: a metallic zip that rises with the speed.
    const auto tip = b.scrape(top, {.level = 0.5f, .grain = 2500.0f, .hardness = 0.85f, .width = 0.02f, .ridges = 0.6f, .stickiness = 0.2f});
    b.stickInHand(stick, kStickGrip, finger, pressure, tip);
    return p;
}

// Crash cymbals: one cymbal on a stand, the same model as the hi-hat's top one, larger and
// thinner, so lower and longer, with more wash (from the cascade alone: no Rattle shimmer needed).
// The strip runs from the bell (the bottom) to the edge (the top): towards the edge the stick's
// shoulder catches it, harder and wider, and the full crash comes out. The bell, at the bottom of the strip, is thick: it rings on its own, clear and
// long, with little wash. It is a small Cymbal of its own, struck by a second stick that strikes
// hard only near the bottom of the strip (the finger takes away its weight and speed further up).
// Pressing the pad grabs the cymbal: lightly, it dulls it; hard, it chokes it (and the bell) and
// stops it rocking. A hit rocks it on its stand (Swing), the more the nearer the edge, and the wash
// swells and fades as it leans towards you and away.
namespace {
struct CrashKind {
    const char* name;
    float pitch;        // Hz
    float decay;        // s: the low modes, which hold the energy the wash is made from (the wash
                        // fades twice as fast as they do, once the cymbal is quiet)
    float highDamping;
    float weight;       // g
    float cascade;
    float washDecay;    // ms
    float bellPitch;    // Hz
    float bellDecay;    // s
    float rate;         // Hz it rocks on the stand
    float kick;         // degrees a full hit at the edge rocks it
    float radius;       // cm
    float level;        // dB
};

// Where the bottom of the strip strikes: the bell, just out from the rod (which holds the middle
// still, so a stick there makes no sound).
constexpr float kBell = 0.12f;
// How far up the strip the bell still sounds out (above it, its stick hardly touches it).
constexpr float kBellReach = 0.35f;
constexpr float kBellLevel = 0.15f; // the small, light bell moves a lot: heard as loud as a crash

SynthPatch makeCrash(const CrashKind& k) {
    Builder b;
    b.patch.name = k.name;
    const auto strike = b.add(NodeType::Strike, 0.05f, 0.1f);
    const auto finger = b.add(NodeType::Finger, 0.05f, 0.3f);
    const auto pressure = b.add(NodeType::Pressure, 0.05f, 0.6f);
    const auto stick = b.add(NodeType::Striker, 0.3f, 0.2f);
    const auto hand = b.add(NodeType::MutingHand, 0.3f, 0.5f);
    const auto cymbal = b.add(NodeType::Cymbal, 0.55f, 0.4f);
    const auto bellStick = b.add(NodeType::Striker, 0.3f, 0.05f);
    const auto bell = b.add(NodeType::Cymbal, 0.55f, 0.1f);
    const auto swing = b.add(NodeType::Swing, 0.8f, 0.55f);
    const auto output = b.add(NodeType::Output, 0.95f, 0.4f);
    const auto tone = b.add(NodeType::Output, 0.95f, 0.7f); // the cymbal's Tone, on its own level

    auto& p = b.patch;
    p.set(stick, param::striker::Hardness, 0.85f);
    p.set(stick, param::striker::Weight, 12.0f);
    p.set(stick, param::striker::Position, kBell); // the bottom of the strip: on the bell, beside the rod
    p.set(stick, param::striker::Width, 0.02f);
    p.set(stick, param::striker::Edge, 0.6f); // the shoulder of the stick on the edge
    p.set(stick, param::striker::Damping, 0.15f);
    p.set(stick, param::striker::Speed, 5.0f);
    // The bell's stick: as the main one at the bottom of the strip; by kBellReach up it is a
    // feather drifting onto it.
    p.set(bellStick, param::striker::Hardness, 0.9f);
    p.set(bellStick, param::striker::Weight, 12.0f);
    p.set(bellStick, param::striker::Position, 0.6f);
    p.set(bellStick, param::striker::Width, 0.02f);
    p.set(bellStick, param::striker::Damping, 0.15f);
    p.set(bellStick, param::striker::Speed, 5.0f);
    p.set(bell, param::body::Pitch, k.bellPitch);
    p.set(bell, param::body::Decay, k.bellDecay);
    p.set(bell, param::body::HighDamping, 0.6f); // its highest partials die first: a clear ping
    p.set(bell, param::body::Weight, 60.0f);
    p.set(bell, param::body::Centre, 0.0f);
    // A light touch is fingertips on the bow, dulling it; pressing harder, the hand moves out and
    // grabs the edge, firmer and firmer, and chokes it.
    p.set(hand, param::hand::Position, 0.4f);
    p.set(hand, param::hand::Width, 0.1f);
    p.set(hand, param::hand::Amount, 0.0f);
    p.set(cymbal, param::body::Pitch, k.pitch);
    p.set(cymbal, param::body::Decay, k.decay);
    p.set(cymbal, param::body::HighDamping, k.highDamping);
    p.set(cymbal, param::body::Weight, k.weight);
    p.set(cymbal, param::body::Centre, 0.0f);
    p.set(cymbal, param::cymbal::Cascade, k.cascade);
    p.set(cymbal, param::cymbal::WashDecay, k.washDecay);
    p.set(swing, param::swing::Rate, k.rate);
    p.set(swing, param::swing::Decay, 12.0f);
    p.set(swing, param::swing::Kick, k.kick);
    p.set(swing, param::swing::Depth, 0.8f);
    p.set(swing, param::swing::Position, 0.0f); // all of it comes from the finger
    p.set(swing, param::swing::Hold, 0.0f);
    p.set(swing, param::swing::Radius, k.radius); // no Clash: nothing is below it
    p.set(output, param::output::Level, k.level);
    p.set(tone, param::output::Level, k.level + kToneLevel);

    b.link(strike, 0, stick);
    b.link(strike, 0, swing);
    b.link(finger, 0, stick, param::striker::Position, 1.0f - kBell);
    b.link(finger, 0, swing, param::swing::Position);
    b.link(stick, 0, cymbal);
    b.link(strike, 0, bellStick);
    {
        const NodeInfo& striker = nodeInfo(NodeType::Striker);
        const float weight = striker.params[param::striker::Weight].toNormalised(12.0f);
        const float speed = striker.params[param::striker::Speed].toNormalised(5.0f);
        b.link(finger, 0, bellStick, param::striker::Weight, -weight / kBellReach);
        b.link(finger, 0, bellStick, param::striker::Speed, -speed / kBellReach);
    }
    b.link(bellStick, 0, bell);
    b.link(pressure, 0, bell, param::body::Decay, -1.0f); // the hand on the cymbal stops the bell too
    b.link(bell, 0, swing, 0, kBellLevel);
    b.link(bell, 1, swing, 0, kBellLevel); // the bell is all tone: it keeps its own level
    b.link(pressure, 0, hand, param::hand::Amount, 0.5f);
    b.link(pressure, 0, hand, param::hand::Position, 0.6f);
    b.link(pressure, 0, swing, param::swing::Hold);
    b.link(hand, 0, cymbal);
    b.link(cymbal, 0, swing);
    b.link(swing, 0, output);
    b.link(cymbal, 1, tone); // low: it hardly swells with the swing
    // The stick's tip over the lathed grooves, as on the hi-hat, but a bigger, thinner cymbal.
    const auto tip = b.scrape(cymbal, {.level = 0.5f, .grain = 2000.0f, .hardness = 0.85f, .width = 0.02f, .ridges = 0.6f, .stickiness = 0.2f});
    b.stickInHand(stick, kStickGrip, finger, pressure, tip);
    // The bell's stick is the same stick: it bounces with it.
    p.set(bellStick, param::striker::Grip, kStickGrip);
    b.link(finger, 2, bellStick, param::striker::Hand);
    b.link(pressure, 0, bellStick, param::striker::Press);
    b.link(tip, 0, bellStick, param::striker::Drag);
    return p;
}
} // namespace

SynthPatch makeThinCrash() {
    return makeCrash({.name = "Thin Crash", .pitch = 300.0f, .decay = 14.0f, .highDamping = 0.35f, .weight = 200.0f,
                      .cascade = 0.1f, .washDecay = 25.0f, .bellPitch = 900.0f, .bellDecay = 3.0f, .rate = 2.6f, .kick = 12.0f,
                      .radius = 20.3f, .level = -5.0f});
}

SynthPatch makeMediumCrash() {
    return makeCrash({.name = "Medium Crash", .pitch = 250.0f, .decay = 25.0f, .highDamping = 0.2f, .weight = 320.0f,
                      .cascade = 0.08f, .washDecay = 40.0f, .bellPitch = 760.0f, .bellDecay = 4.5f, .rate = 2.1f, .kick = 9.0f,
                      .radius = 22.9f, .level = -8.5f});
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
    // Smooth rosewood: hardly any grit, but a gripping finger (or a bow) sets it singing.
    b.scrape(bar, {.level = 0.2f, .grain = 700.0f, .hardness = 0.5f, .width = 0.03f, .stickiness = 0.5f});
    return p;
}

} // namespace totem
