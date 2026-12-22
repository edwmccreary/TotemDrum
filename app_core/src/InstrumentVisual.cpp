#include "totem/app/InstrumentVisual.h"

#include "totem/app/DrumMachine.h"
#include "totem/app/Screen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace totem::app {

namespace {

constexpr float kPi = 3.14159265f;
constexpr auto kWidth = static_cast<float>(kScreenWidth);
constexpr auto kHeight = static_cast<float>(kScreenHeight);

// Slow motion: the lowest mode of a 100 Hz drum turns this often per second on the screen.
constexpr float kSlowMotionHz = 1.5f;
// Brightness covers this many tenfold steps of speed, so the whole decay can be seen.
constexpr float kDecades = 3.0f;
// Speed that shows at full brightness, in units of referenceSpeed().
constexpr float kFullBrightness = 4.0f;
constexpr double kStrikeSeconds = 0.7;      // a striker stays this long
constexpr double kFollowSeconds = 0.04;     // and follows the late finger position this long
constexpr float kCardX = 578.0f;            // the column on the right (the instrument from the side)
constexpr float kCardW = 206.0f;
constexpr float kCardH = 86.0f;             // a card, at full size
// The parts of the picture, as they are drawn before being fitted into their zone of the screen.
constexpr Rect kMainZone{30.0f, 10.0f, 510.0f, 465.0f};                  // the view from above
constexpr Rect kSideZone{kCardX - 6.0f, 24.0f, kCardW + 12.0f, 450.0f}; // the instrument from the side
constexpr Rect kSampleZone{150.0f, 20.0f, 500.0f, 440.0f};              // a sample pad's strip
constexpr float kSideTop = 30.0f, kSideBottom = kHeight - 14.0f;
constexpr float kSmallestText = 10.0f;

bool isCard(NodeType type) {
    return type == NodeType::Filter || type == NodeType::Drive || type == NodeType::Output || type == NodeType::Lfo ||
           type == NodeType::Envelope || type == NodeType::Random;
}

// How wide each card is in a row of `columns` across `width`: no wider than 85 % of full size.
float cardWidth(float width, int columns) {
    constexpr float kGap = 6.0f;
    return std::min(0.85f * kCardW, (width - kGap * static_cast<float>(columns + 1)) / static_cast<float>(columns));
}

int cardCount(const InstrumentView& view) {
    int cards = 0;
    for (int i = 0; i < view.nodeCount; ++i)
        cards += isCard(view.nodes[static_cast<std::size_t>(i)].type) ? 1 : 0;
    return cards;
}

float settingValue(const NodeView& node, int param) {
    const auto& params = nodeInfo(node.type).params;
    if (param < 0 || static_cast<std::size_t>(param) >= params.size())
        return 0.0f;
    return params[static_cast<std::size_t>(param)].toValue(node.params[static_cast<std::size_t>(param)]);
}

// 0 at lo, 1 at hi, evenly per octave.
float logPosition(float x, float lo, float hi) {
    if (x <= 0.0f)
        return 0.0f;
    return std::clamp(std::log(x / lo) / std::log(hi / lo), 0.0f, 1.0f);
}

// Low = red, high = violet, like light.
float pitchHue(float hz, float lo = 50.0f, float hi = 1500.0f) { return 0.8f * logPosition(hz, lo, hi); }

// 0..1 brightness for a level, over kDecades tenfold steps below `full`.
float brightness(float level, float full = 1.0f) {
    if (level <= 0.0f)
        return 0.0f;
    return std::clamp(1.0f + std::log10(level / full) / kDecades, 0.0f, 1.0f);
}

// A speed of the surface: warm moving up, cool moving down, brighter the faster.
Colour fieldColour(float speed) {
    const float b = brightness(std::abs(speed), kFullBrightness);
    if (b <= 0.0f)
        return {0.0f, 0.0f, 0.0f, 1.0f};
    const float hue = speed > 0.0f ? 0.0f + 0.16f * b : 0.74f - 0.24f * b;
    const float white = b * b * b * b;
    return hsv(hue, 1.0f - 0.75f * white, std::pow(b, 1.3f));
}

Vec2 rotate(Vec2 v, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

Vec2 perpendicular(Vec2 v) { return {-v.y, v.x}; }

const NodeView* firstOfType(const InstrumentView& view, NodeType type) {
    for (int i = 0; i < view.nodeCount; ++i)
        if (view.nodes[static_cast<std::size_t>(i)].type == type)
            return &view.nodes[static_cast<std::size_t>(i)];
    return nullptr;
}

// Filled shapes that may have dents: a fan of triangles from `centre`.
void fan(Canvas& canvas, Vec2 centre, const std::vector<Vec2>& rim, Colour colour) {
    std::vector<Vec2> points;
    points.reserve(rim.size() + 1);
    points.push_back(centre);
    points.insert(points.end(), rim.begin(), rim.end());
    std::vector<Colour> colours(points.size(), colour);
    std::vector<std::uint16_t> triangles;
    for (std::size_t i = 0; i < rim.size(); ++i) {
        triangles.push_back(0);
        triangles.push_back(static_cast<std::uint16_t>(1 + i));
        triangles.push_back(static_cast<std::uint16_t>(1 + (i + 1) % rim.size()));
    }
    canvas.mesh(points, colours, triangles);
}

void annulus(Canvas& canvas, Vec2 centre, float inner, float outer, Colour colour) {
    constexpr int kSteps = 96;
    std::vector<Vec2> points;
    std::vector<std::uint16_t> triangles;
    for (int i = 0; i < kSteps; ++i) {
        const float a = 2.0f * kPi * static_cast<float>(i) / kSteps;
        const Vec2 d{std::sin(a), -std::cos(a)};
        points.push_back(centre + d * inner);
        points.push_back(centre + d * outer);
        const auto j = static_cast<std::uint16_t>(2 * i);
        const auto n = static_cast<std::uint16_t>(2 * ((i + 1) % kSteps));
        triangles.insert(triangles.end(), {j, static_cast<std::uint16_t>(j + 1), n, n, static_cast<std::uint16_t>(j + 1),
                                           static_cast<std::uint16_t>(n + 1)});
    }
    std::vector<Colour> colours(points.size(), colour);
    canvas.mesh(points, colours, triangles);
}

// An ellipse, or with exponent below 2 a rounded diamond, pointed star below 1.
std::vector<Vec2> superellipse(Vec2 centre, Vec2 axis, float along, float across, float exponent, int steps = 48) {
    const Vec2 side = perpendicular(axis);
    std::vector<Vec2> out;
    out.reserve(static_cast<std::size_t>(steps));
    const float power = 2.0f / exponent;
    for (int i = 0; i < steps; ++i) {
        const float t = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(steps);
        const float c = std::cos(t), s = std::sin(t);
        const float x = along * std::copysign(std::pow(std::abs(c), power), c);
        const float y = across * std::copysign(std::pow(std::abs(s), power), s);
        out.push_back(centre + axis * x + side * y);
    }
    return out;
}

void rectangle(Canvas& canvas, float x, float y, float w, float h, Colour fillColour, Colour edge, float width) {
    const Vec2 corners[] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
    if (fillColour.a > 0.0f)
        canvas.fill(corners, fillColour);
    if (edge.a > 0.0f)
        canvas.polyline(corners, edge, width, true);
}

// --- Tambourine ---
constexpr float kGripHalfAngle = 0.4f; // radians either side of the bottom kept free for the hand
const Colour kSkin = hsv(0.07f, 0.45f, 0.85f);
const Colour kChokeColour = hsv(0.75f, 0.3f, 0.95f);

// Where slot `slot` of row `row` is round the frame: radians clockwise from the top, seen from above.
// The second row sits between the first one's slots.
float slotAngle(int row, int slot, int slots) {
    const float span = 2.0f * kPi - 2.0f * kGripHalfAngle;
    return kPi + kGripHalfAngle +
           span * (static_cast<float>(slot) + 0.25f + 0.5f * static_cast<float>(row)) / static_cast<float>(std::max(1, slots));
}

Vec2 around(Vec2 centre, float angle, float r) { return centre + Vec2{std::sin(angle), -std::cos(angle)} * r; }

Colour metal(bool brass, float glow, float shade = 1.0f) {
    return brass ? hsv(0.12f, 0.6f - 0.3f * glow, shade * (0.4f + 0.6f * glow)) : hsv(0.58f, 0.1f, shade * (0.45f + 0.55f * glow));
}

} // namespace

float InstrumentVisual::random() noexcept {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return static_cast<float>(random_ & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}

// --- Tables -------------------------------------------------------------------------------------

void InstrumentVisual::buildHeadTables(NodeType type) {
    const int modes = synth::modeCount(type);
    radial_.assign(static_cast<std::size_t>((kRings + 1) * synth::kMaxModes), 0.0f);
    for (int k = 0; k < modes; ++k) {
        lines_[static_cast<std::size_t>(k)] = std::min(synth::modeLines(type, k), kMaxLines - 1);
        for (int ring = 0; ring <= kRings; ++ring)
            radial_[static_cast<std::size_t>(ring * synth::kMaxModes + k)] =
                synth::modeRadial(type, k, static_cast<float>(ring) / kRings);
    }
    angular_.assign(static_cast<std::size_t>(kSpokes * kMaxLines), 0.0f);
    for (int spoke = 0; spoke < kSpokes; ++spoke)
        for (int m = 0; m < kMaxLines; ++m)
            angular_[static_cast<std::size_t>(spoke * kMaxLines + m)] =
                std::cos(static_cast<float>(m) * 2.0f * kPi * static_cast<float>(spoke) / kSpokes);

    auto at = [](int ring, int spoke) { return static_cast<std::uint16_t>(1 + (ring - 1) * kSpokes + spoke % kSpokes); };
    headTriangles_.clear();
    for (int s = 0; s < kSpokes; ++s)
        headTriangles_.insert(headTriangles_.end(), {0, at(1, s), at(1, s + 1)});
    for (int ring = 1; ring < kRings; ++ring)
        for (int s = 0; s < kSpokes; ++s)
            headTriangles_.insert(headTriangles_.end(), {at(ring, s), at(ring + 1, s), at(ring + 1, s + 1), at(ring, s),
                                                         at(ring + 1, s + 1), at(ring, s + 1)});
    headType_ = type;
    headReady_ = true;
}

void InstrumentVisual::buildBarTables() {
    barShapes_.assign(static_cast<std::size_t>((kSlices + 1) * synth::kMaxModes), 0.0f);
    for (int i = 0; i <= kSlices; ++i)
        synth::modeShapesAt(NodeType::Bar, 2.0f * static_cast<float>(i) / kSlices - 1.0f,
                            &barShapes_[static_cast<std::size_t>(i * synth::kMaxModes)]);
    barTriangles_.clear();
    for (int i = 0; i < kSlices; ++i) {
        const auto a = static_cast<std::uint16_t>(2 * i);
        barTriangles_.insert(barTriangles_.end(), {a, static_cast<std::uint16_t>(a + 1), static_cast<std::uint16_t>(a + 2),
                                                   static_cast<std::uint16_t>(a + 2), static_cast<std::uint16_t>(a + 1),
                                                   static_cast<std::uint16_t>(a + 3)});
    }
    barReady_ = true;
}

// --- Drawing ------------------------------------------------------------------------------------

InstrumentVisual::Zones InstrumentVisual::zones(const InstrumentView& view, Rect area, bool side) {
    constexpr float kLabel = 22.0f, kGap = 6.0f;
    const int cards = cardCount(view);
    const int columns = std::min(cards, 3);
    const int rows = columns > 0 ? (cards + columns - 1) / columns : 0;
    const float cellW = columns > 0 ? cardWidth(area.w, columns) : 0.0f;
    const float cellH = cellW * kCardH / kCardW;
    const float band = rows > 0 ? static_cast<float>(rows) * (cellH + kGap) + kGap : 0.0f;
    Zones z;
    const Rect top{area.x, area.y + kLabel, area.w, area.h - kLabel - band};
    z.main = top;
    if (side) {
        const float w = 0.38f * top.w;
        z.side = {top.x + top.w - w, top.y, w, top.h};
        z.main.w -= w;
    }
    z.cards = {area.x, area.y + area.h - band, area.w, band};
    return z;
}

void InstrumentVisual::draw(Canvas& canvas, const InstrumentView& view, const TouchPadState* touch, double seconds,
                            Rect area) {
    const float dt = lastSeconds_ < 0.0 ? 0.0f : static_cast<float>(std::clamp(seconds - lastSeconds_, 0.0, 0.1));
    lastSeconds_ = seconds;
    if (view.hits != hits_) {
        hits_ = view.hits;
        hitAt_ = seconds;
        hitVelocity_ = view.velocity;
    }
    if (view.pad != pad_) {
        pad_ = view.pad;
        strikes_.clear();
        sparks_.clear();
        strikeCounts_.clear();
        phase_.fill(0.0f);
        frontPhase_.fill(0.0f);
        direction_.fill(1.0f);
        peakEnergy_ = 0.0f;
        haveStrike_ = false;
        bodyId_ = 0;
        flash_.fill(0.0f);
        jinglePeak_ = 0.0f;
        frameTrail_.clear();
        tiltTrail_.clear();
    }

    if (view.pad < 0) {
        const Vec2 c = area.centre();
        canvas.text(c, 48.0f, {0.5f, 0.5f, 0.5f, 1.0f}, "main");
        canvas.text(c + Vec2{0.0f, 0.16f * area.h}, 18.0f, {0.35f, 0.35f, 0.35f, 1.0f}, "strike a pad");
        return;
    }
    char label[16];
    std::snprintf(label, sizeof(label), "PAD %d", view.pad + 1);
    canvas.text({area.x + 34.0f, area.y + 14.0f}, 16.0f, {0.55f, 0.55f, 0.55f, 1.0f}, label);

    if (view.synth) {
        track(view, seconds, dt);
        drawSynth(canvas, view, touch, seconds, dt, area);
    } else {
        drawSample(canvas, view, touch, seconds, area);
    }
}

void InstrumentVisual::track(const InstrumentView& view, double seconds, float dt) {
    const BodyView* body = view.bodyCount > 0 ? &view.bodies[0] : nullptr;
    if (body != nullptr && body->id != bodyId_) {
        bodyId_ = body->id;
        phase_.fill(0.0f);
        frontPhase_.fill(0.0f);
        peakEnergy_ = 0.0f;
    }

    // New strikes.
    for (int i = 0; i < view.nodeCount; ++i) {
        const NodeView& n = view.nodes[static_cast<std::size_t>(i)];
        if (n.type != NodeType::Striker && n.type != NodeType::Noise)
            continue;
        auto seen = std::find_if(strikeCounts_.begin(), strikeCounts_.end(), [&](const auto& s) { return s.first == n.id; });
        if (seen == strikeCounts_.end()) {
            // First sight, usually because this pad was just struck: show that strike.
            strikeCounts_.emplace_back(n.id, n.strikes);
            if (n.strikes == 0 || seconds - hitAt_ > 0.1)
                continue;
        } else {
            if (n.strikes == seen->second)
                continue;
            const bool more = n.strikes > seen->second;
            seen->second = n.strikes;
            if (!more) // the instrument was rebuilt
                continue;
        }
        if (n.type == NodeType::Striker) {
            Strike s;
            s.striker = n.id;
            s.at = seconds;
            s.velocity = n.velocity;
            s.params = n.params;
            strikes_.push_back(s);
            if (body != nullptr && n.touches == body->id) {
                phase_.fill(0.0f);
                frontPhase_.fill(0.0f);
                peakEnergy_ = 0.0f;
            }
        } else { // Noise: a burst of sparks at the strike
            const float decay = settingValue(n, param::noise::Decay) * 0.001f;
            const float hue = pitchHue(settingValue(n, param::noise::Tone), 200.0f, 16000.0f);
            const float focus = n.params[param::noise::Focus];
            const int count = static_cast<int>(8.0f + 40.0f * n.velocity);
            for (int k = 0; k < count; ++k) {
                Spark spark;
                const float angle = 2.0f * kPi * random();
                const float speed = (60.0f + 220.0f * random()) * (0.4f + n.velocity);
                spark.velocity = {std::cos(angle) * speed, std::sin(angle) * speed};
                spark.life = std::clamp(0.12f + decay * 6.0f, 0.12f, 0.9f) * (0.5f + 0.5f * random());
                spark.hue = hue + 0.05f * (random() - 0.5f);
                spark.streak = random() < focus;
                spark.position = {-1.0f, -1.0f}; // placed at the strike when drawn
                sparks_.push_back(spark);
            }
        }
    }
    strikes_.erase(std::remove_if(strikes_.begin(), strikes_.end(),
                                  [&](const Strike& s) { return seconds - s.at > kStrikeSeconds; }),
                   strikes_.end());
    for (Strike& s : strikes_) // the finger position arrives a little after the strike
        if (seconds - s.at < kFollowSeconds)
            if (const NodeView* n = view.node(s.striker))
                s.params = n->params;

    if (body == nullptr)
        return;
    // Which way each mode set off: the way it moves where the latest strike on the body landed.
    for (auto s = strikes_.rbegin(); s != strikes_.rend(); ++s) {
        const NodeView* n = view.node(s->striker);
        if (n == nullptr || n->touches != body->id)
            continue;
        if (seconds - s->at < kFollowSeconds + 0.02) {
            NodeView striker;
            striker.type = NodeType::Striker;
            striker.params = s->params;
            std::array<float, synth::kMaxModes> shapes{};
            synth::modeShapesAt(body->type, placeOf(view, settingValue(striker, param::striker::Position)), shapes.data());
            for (std::size_t k = 0; k < shapes.size(); ++k)
                direction_[k] = shapes[k] < 0.0f ? -1.0f : 1.0f;
        }
        break;
    }
    // Slow motion.
    const float f0 = kSlowMotionHz * std::sqrt(std::max(body->pitch, 1.0f) / 100.0f);
    for (int k = 0; k < body->modes; ++k) {
        float& p = phase_[static_cast<std::size_t>(k)];
        p += 2.0f * kPi * f0 * body->ratio[static_cast<std::size_t>(k)] * dt;
        p -= 2.0f * kPi * std::floor(p / (2.0f * kPi));
    }
    if (view.bodyCount > 1) { // a second body, in slow motion like the first
        const BodyView& second = view.bodies[1];
        const float f1 = kSlowMotionHz * std::sqrt(std::max(second.pitch, 1.0f) / 100.0f);
        for (int k = 0; k < second.modes; ++k) {
            float& p = frontPhase_[static_cast<std::size_t>(k)];
            p += 2.0f * kPi * f1 * second.ratio[static_cast<std::size_t>(k)] * dt;
            p -= 2.0f * kPi * std::floor(p / (2.0f * kPi));
        }
    }
    float energy = 0.0f;
    for (int k = 0; k < body->modes; ++k)
        energy += body->amplitude[static_cast<std::size_t>(k)] * body->amplitude[static_cast<std::size_t>(k)];
    peakEnergy_ = std::max(peakEnergy_, energy);
    const NodeView* node = view.node(body->id);
    const float tension = node != nullptr ? settingValue(*node, param::body::Tension) : 0.0f;
    const float glow = tension > 0.01f ? std::clamp(body->bend / tension, 0.0f, 1.0f) : 0.0f;
    tensionGlow_ = std::max(glow, tensionGlow_ - dt * 3.0f);
}

float InstrumentVisual::referenceSpeed(const InstrumentView& view, const BodyView& body) const {
    // What a full strike sets the surface moving at: about (striker mass / body mass) x 2 x speed.
    const NodeView* node = view.node(body.id);
    const float bodyGrams = node != nullptr ? settingValue(*node, param::body::Weight) : 100.0f;
    for (int i = 0; i < view.nodeCount; ++i) {
        const NodeView& n = view.nodes[static_cast<std::size_t>(i)];
        if (n.type == NodeType::Striker && n.touches == body.id)
            return 2.0f * settingValue(n, param::striker::Weight) / bodyGrams * settingValue(n, param::striker::Speed);
    }
    return 0.05f;
}

// A position on the strip -> -1..1 across the body, as the synthesizer does it (the centre can be anywhere).
float InstrumentVisual::placeOf(const InstrumentView& view, float position) const {
    if (view.bodyCount > 0)
        if (const NodeView* body = view.node(view.bodies[0].id)) {
            const float centre = settingValue(*body, param::body::Centre);
            return std::clamp((position - centre) / std::max(centre, 1.0f - centre), -1.0f, 1.0f);
        }
    return 2.0f * position - 1.0f;
}

Vec2 InstrumentVisual::stripPoint(const InstrumentView& view, const Layout& layout, float position) const {
    return layout.centre + layout.axis * (placeOf(view, position) * layout.stripScale);
}

void InstrumentVisual::drawSynth(Canvas& screen, const InstrumentView& view, const TouchPadState* touch, double seconds,
                                 float dt, Rect area) {
    const BodyView* body = view.bodyCount > 0 ? &view.bodies[0] : nullptr;
    const NodeView* bodyNode = body != nullptr ? view.node(body->id) : nullptr;
    const NodeView* stop = nullptr; // on the body
    for (int i = 0; i < view.nodeCount && body != nullptr; ++i)
        if (const NodeView& n = view.nodes[static_cast<std::size_t>(i)]; n.type == NodeType::Stop && n.touches == body->id)
            stop = &n;
    const bool cymbal = body != nullptr && body->type == NodeType::Cymbal;
    const BodyView* front = nullptr; // a kick's front head: a second Head that hears the first
    if (body != nullptr && body->type == NodeType::Head && view.bodyCount > 1 && view.bodies[1].type == NodeType::Head)
        if (const NodeView* f = view.node(view.bodies[1].id); f != nullptr && f->hears == body->id)
            front = &view.bodies[1];
    const bool tambourine = view.jingles.id != 0;
    const NodeView* swing = cymbal && stop == nullptr ? firstOfType(view, NodeType::Swing) : nullptr; // a crash
    const BodyView* bell = cymbal && view.bodyCount > 1 && view.bodies[1].type == NodeType::Cymbal ? &view.bodies[1] : nullptr;
    const Zones z = zones(view, area, tambourine || (stop != nullptr && cymbal) || front != nullptr || swing != nullptr);
    TransformCanvas canvas(screen, kMainZone, z.main);
    TransformCanvas sideCanvas(screen, kSideZone, z.side);
    canvas.setSmallestText(kSmallestText);
    sideCanvas.setSmallestText(kSmallestText);
    drawCards(screen, view, seconds, z.cards);
    if (tambourine) {
        drawTambourine(canvas, sideCanvas, view, touch, seconds, dt);
        return;
    }
    const NodeView* sideNode = firstOfType(view, NodeType::Side);
    const float shift = sideNode != nullptr ? 14.0f * sideNode->control[0] : 0.0f;

    Layout layout;
    if (body != nullptr && body->type == NodeType::Bar) {
        const float hz = bodyNode != nullptr ? settingValue(*bodyNode, param::body::Pitch) * std::exp2(view.semitones / 12.0f) : 440.0f;
        const float grams = bodyNode != nullptr ? settingValue(*bodyNode, param::body::Weight) : 100.0f;
        layout.bar = true;
        layout.centre = {285.0f + shift, 165.0f};
        layout.halfLength = 235.0f - 95.0f * logPosition(hz, 100.0f, 2000.0f);
        layout.halfWidth = 24.0f + 22.0f * logPosition(grams, 20.0f, 500.0f);
        layout.axis = {1.0f, 0.0f};
        layout.stripScale = layout.halfLength;
    } else if (body != nullptr && body->type == NodeType::Cymbal) {
        const float hz = bodyNode != nullptr ? settingValue(*bodyNode, param::body::Pitch) : 400.0f;
        layout.cymbal = true;
        layout.centre = {285.0f + shift, 245.0f};
        layout.radius = 168.0f - 40.0f * logPosition(hz, 200.0f, 2000.0f);
        layout.axis = {0.0f, -1.0f};
        layout.stripScale = layout.radius * synth::stripRadius(NodeType::Cymbal);
    } else {
        const float hz = bodyNode != nullptr ? settingValue(*bodyNode, param::body::Pitch) : 150.0f;
        layout.centre = {285.0f + shift, 245.0f};
        layout.radius = 172.0f - 40.0f * logPosition(hz, 60.0f, 600.0f);
        layout.axis = {0.0f, -1.0f};
        layout.stripScale = layout.radius * synth::kStripRadius;
    }

    if (body != nullptr) {
        int tubes = 0;
        for (int i = 0; i < view.nodeCount; ++i)
            if (view.nodes[static_cast<std::size_t>(i)].type == NodeType::Tube)
                drawTube(canvas, view, view.nodes[static_cast<std::size_t>(i)], layout, tubes++);
        if (stop != nullptr && layout.cymbal)
            drawUnderCymbal(canvas, *stop, layout);
        if (layout.bar)
            drawBar(canvas, view, *body, layout);
        else
            drawHead(canvas, view, *body, layout);
        if (layout.cymbal)
            drawCymbalMarks(canvas, layout);
        if (bell != nullptr)
            drawBell(canvas, *bell, layout);
        for (int i = 0; i < view.nodeCount; ++i) {
            const NodeView& n = view.nodes[static_cast<std::size_t>(i)];
            if (n.type == NodeType::Rattle && layout.cymbal)
                drawShimmer(canvas, view, n, layout);
            else if (n.type == NodeType::Rattle)
                drawRattle(canvas, n, layout);
        }
        drawRim(canvas, view, *body, layout);
        if (stop != nullptr)
            drawStopContact(canvas, view, *stop, layout);
        drawDecay(canvas, *body, layout);
        for (int i = 0; i < view.nodeCount; ++i) {
            const NodeView& n = view.nodes[static_cast<std::size_t>(i)];
            if ((n.type == NodeType::MutingHand || n.type == NodeType::ForceInput) && n.touches == body->id)
                drawHand(canvas, view, n, layout);
        }
        drawScrape(canvas, view, layout, seconds);
    } else {
        layout.centre = {285.0f, 240.0f};
        layout.stripScale = 160.0f;
    }
    drawPressure(canvas, view, layout);
    drawStrikes(canvas, view, layout, seconds);
    drawNoise(canvas, view, dt);
    if (stop != nullptr && layout.cymbal)
        drawHiHatSide(sideCanvas, view, *body, *stop, firstOfType(view, NodeType::Swing), touch, kSideTop, kSideBottom);
    if (front != nullptr)
        drawKickSide(sideCanvas, view, *body, *front, layout, seconds, kSideTop, kSideBottom);
    if (swing != nullptr)
        drawCrashSide(sideCanvas, view, *body, bell, *swing, seconds, kSideTop, kSideBottom);
}

void InstrumentVisual::drawHead(Canvas& canvas, const InstrumentView& view, const BodyView& body, const Layout& layout) {
    if (!headReady_ || headType_ != body.type)
        buildHeadTables(body.type);
    std::array<float, synth::kMaxModes> weight{};
    const float reference = std::max(referenceSpeed(view, body), 1e-6f);
    for (int k = 0; k < body.modes; ++k) {
        const auto i = static_cast<std::size_t>(k);
        weight[i] = direction_[i] * body.amplitude[i] / reference * std::cos(phase_[i]);
    }
    // Per ring, add the modes up by their number of still lines, then go round the ring.
    std::vector<float> sums(static_cast<std::size_t>((kRings + 1) * kMaxLines), 0.0f);
    for (int ring = 0; ring <= kRings; ++ring)
        for (int k = 0; k < body.modes; ++k) {
            const auto i = static_cast<std::size_t>(k);
            if (weight[i] != 0.0f)
                sums[static_cast<std::size_t>(ring * kMaxLines + lines_[i])] +=
                    weight[i] * radial_[static_cast<std::size_t>(ring * synth::kMaxModes + k)];
        }
    points_.clear();
    colours_.clear();
    points_.push_back(layout.centre);
    colours_.push_back(fieldColour(sums[0]));
    for (int ring = 1; ring <= kRings; ++ring) {
        const float r = layout.radius * static_cast<float>(ring) / kRings;
        const float* s = &sums[static_cast<std::size_t>(ring * kMaxLines)];
        for (int spoke = 0; spoke < kSpokes; ++spoke) {
            const float a = 2.0f * kPi * static_cast<float>(spoke) / kSpokes;
            const float* c = &angular_[static_cast<std::size_t>(spoke * kMaxLines)];
            float speed = 0.0f;
            for (int m = 0; m < kMaxLines; ++m)
                speed += s[m] * c[m];
            points_.push_back(layout.centre + Vec2{std::sin(a), -std::cos(a)} * r);
            colours_.push_back(fieldColour(speed));
        }
    }
    canvas.mesh(points_, colours_, headTriangles_);
}

void InstrumentVisual::drawBar(Canvas& canvas, const InstrumentView& view, const BodyView& body, const Layout& layout) {
    if (!barReady_)
        buildBarTables();
    const float reference = std::max(referenceSpeed(view, body), 1e-6f);
    points_.clear();
    colours_.clear();
    std::vector<Vec2> top, bottom;
    for (int i = 0; i <= kSlices; ++i) {
        float speed = 0.0f;
        for (int k = 0; k < body.modes; ++k) {
            const auto m = static_cast<std::size_t>(k);
            speed += direction_[m] * body.amplitude[m] / reference * std::cos(phase_[m]) *
                     barShapes_[static_cast<std::size_t>(i * synth::kMaxModes + k)];
        }
        // Seen from above, and bent a little as if seen from the side too.
        const float x = layout.centre.x + layout.halfLength * (2.0f * static_cast<float>(i) / kSlices - 1.0f);
        const float bend = -std::clamp(speed / kFullBrightness, -1.0f, 1.0f) * 10.0f;
        const float y = layout.centre.y + bend;
        top.push_back({x, y - layout.halfWidth});
        bottom.push_back({x, y + layout.halfWidth});
        points_.push_back(top.back());
        points_.push_back(bottom.back());
        const Colour c = fieldColour(speed);
        colours_.push_back(c);
        colours_.push_back(c);
    }
    canvas.mesh(points_, colours_, barTriangles_);
    barOutline_ = top;
    barOutline_.insert(barOutline_.end(), bottom.rbegin(), bottom.rend());
}

void InstrumentVisual::drawRim(Canvas& canvas, const InstrumentView& view, const BodyView& body, const Layout& layout) {
    const NodeView* node = view.node(body.id);
    const float grams = node != nullptr ? settingValue(*node, param::body::Weight) : 100.0f;
    const float width = 2.0f + 7.0f * logPosition(grams, 10.0f, 500.0f);
    const float glow = tensionGlow_;
    const Colour rim = hsv(pitchHue(body.pitch), 0.85f - 0.75f * glow, 0.65f + 0.35f * glow);
    if (layout.bar)
        canvas.polyline(barOutline_, rim, width, true);
    else
        canvas.circle(layout.centre, layout.radius + width / 2.0f, rim, width);

    // The strip.
    const Vec2 a = stripPoint(view, layout, 0.0f);
    const Vec2 b = stripPoint(view, layout, 1.0f);
    const Colour strip{1.0f, 1.0f, 1.0f, 0.3f};
    canvas.line(a, b, strip, 1.5f);
    canvas.disc(a, 3.0f, strip);
    canvas.disc(b, 3.0f, strip);
}

void InstrumentVisual::drawDecay(Canvas& canvas, const BodyView& body, const Layout& layout) {
    float energy = 0.0f;
    for (int k = 0; k < body.modes; ++k)
        energy += body.amplitude[static_cast<std::size_t>(k)] * body.amplitude[static_cast<std::size_t>(k)];
    float left = 0.0f; // of the 60 dB
    if (peakEnergy_ > 0.0f && energy > 0.0f)
        left = std::clamp(1.0f + 10.0f * std::log10(energy / peakEnergy_) / 60.0f, 0.0f, 1.0f);
    const Colour colour = hsv(0.33f * left, 0.9f, 1.0f);
    const Colour track{1.0f, 1.0f, 1.0f, 0.1f};
    if (layout.bar) {
        const float y = layout.centre.y - layout.halfWidth - 32.0f;
        const float x0 = layout.centre.x - layout.halfLength;
        canvas.line({x0, y}, {x0 + 2.0f * layout.halfLength, y}, track, 4.0f);
        if (left > 0.0f)
            canvas.line({x0, y}, {x0 + 2.0f * layout.halfLength * left, y}, colour, 4.0f);
        return;
    }
    const float r = layout.radius * 1.33f;
    canvas.circle(layout.centre, r, track, 4.0f);
    if (left <= 0.0f)
        return;
    std::vector<Vec2> arc;
    const int steps = std::max(2, static_cast<int>(120.0f * left));
    for (int i = 0; i <= steps; ++i) {
        const float a = 2.0f * kPi * left * static_cast<float>(i) / static_cast<float>(steps);
        arc.push_back(layout.centre + Vec2{std::sin(a), -std::cos(a)} * r);
    }
    canvas.polyline(arc, colour, 4.0f, false);
}

void InstrumentVisual::drawTube(Canvas& canvas, const InstrumentView& view, const NodeView& tube, const Layout& layout,
                                int index) {
    const float hz = settingValue(tube, param::tube::Pitch) *
                     std::exp2(view.semitones * settingValue(tube, param::tube::FollowPitch) / 12.0f);
    const float hue = pitchHue(hz);
    const float shape = settingValue(tube, param::tube::Shape);
    const float overtones = settingValue(tube, param::tube::Overtones);
    const float glow = brightness(tube.level, 2.0f);
    const Colour wall = hsv(hue, 0.6f, 0.55f);
    const float t = static_cast<float>(lastSeconds_);
    const float wobbleHz = kSlowMotionHz * std::sqrt(hz / 100.0f);

    if (!layout.bar) { // a ring around the head: the shell or bowl seen from above
        const float inner = layout.radius * (1.05f + 0.13f * static_cast<float>(index));
        const float outer = inner + layout.radius * 0.12f;
        if (shape < 0.99f) // closed: a floor
            annulus(canvas, layout.centre, inner, outer, hsv(hue, 0.5f, 0.2f, 1.0f - shape));
        if (glow > 0.0f)
            annulus(canvas, layout.centre, inner, outer, hsv(hue, 0.9f, 0.3f + 0.6f * glow, 0.6f * glow));
        float level = 1.0f;
        for (int k = 0; k < 4; ++k) { // its resonances
            const float r = inner + (outer - inner) * (static_cast<float>(k) + 0.5f) / 4.0f +
                            1.5f * glow * std::sin(2.0f * kPi * wobbleHz * static_cast<float>(k + 1) * t);
            canvas.circle(layout.centre, r, hsv(hue, 0.4f, 1.0f, 0.15f + 0.85f * glow * level), 1.0f);
            level *= overtones;
        }
        canvas.circle(layout.centre, outer, wall, 2.0f);
        canvas.circle(layout.centre, inner, withAlpha(wall, 0.6f), 1.0f);
        return;
    }
    // A pipe under the bar, seen from the side: lower pitch, longer pipe.
    const float x = layout.centre.x - 34.0f + 80.0f * static_cast<float>(index);
    const float w = 68.0f;
    const float top = layout.centre.y + layout.halfWidth + 26.0f;
    const float length = std::min(kHeight - 14.0f - top, 70.0f + 170.0f * (1.0f - logPosition(hz, 100.0f, 2000.0f)));
    rectangle(canvas, x, top, w, length, hsv(hue, 0.9f, 0.3f + 0.6f * glow, 0.6f * glow), {}, 0.0f);
    float level = 1.0f;
    for (int k = 0; k < 4; ++k) {
        std::vector<Vec2> wave;
        const float swing = 14.0f * glow * level * std::sin(2.0f * kPi * wobbleHz * static_cast<float>(k + 1) * t);
        for (int i = 0; i <= 24; ++i) {
            const float u = static_cast<float>(i) / 24.0f;
            wave.push_back({x + w / 2.0f + swing * std::cos(kPi * static_cast<float>(k + 1) * u), top + u * length});
        }
        canvas.polyline(wave, hsv(hue, 0.4f, 1.0f, 0.12f + 0.8f * glow * level), 1.0f, false);
        level *= overtones;
    }
    canvas.line({x, top}, {x, top + length}, wall, 2.0f);
    canvas.line({x + w, top}, {x + w, top + length}, wall, 2.0f);
    if (shape < 0.99f)
        canvas.line({x, top + length}, {x + w, top + length}, withAlpha(wall, 1.0f - shape), 3.0f);
}

void InstrumentVisual::drawRattle(Canvas& canvas, const NodeView& rattle, const Layout& layout) {
    const float hue = pitchHue(settingValue(rattle, param::rattle::Tone), 200.0f, 16000.0f);
    const float gap = settingValue(rattle, param::rattle::Gap);
    const float buzz = brightness(rattle.level, 0.2f);
    const float drop = 2.0f + 60.0f * gap;
    constexpr int kWires = 9;
    constexpr int kSteps = 28;
    for (int pass = 0; pass < 2; ++pass) { // shadow, then wires
        for (int w = 0; w < kWires; ++w) {
            const float u = (static_cast<float>(w) / (kWires - 1) - 0.5f);
            Vec2 a, b;
            if (layout.bar) {
                const float y = layout.centre.y + u * 1.2f * layout.halfWidth;
                a = {layout.centre.x - 0.9f * layout.halfLength, y};
                b = {layout.centre.x + 0.9f * layout.halfLength, y};
            } else {
                const float d = u * 0.6f * layout.radius;
                const float half = std::sqrt(layout.radius * layout.radius - d * d) * 0.9f;
                a = {layout.centre.x - half, layout.centre.y + d};
                b = {layout.centre.x + half, layout.centre.y + d};
            }
            std::vector<Vec2> wire;
            for (int i = 0; i <= kSteps; ++i) {
                const float f = static_cast<float>(i) / kSteps;
                const float jitter = pass == 1 ? 3.0f * buzz * (random() - 0.5f) * 2.0f : 0.0f;
                wire.push_back(a + (b - a) * f + Vec2{0.0f, jitter});
            }
            if (pass == 0) {
                for (Vec2& p : wire)
                    p = p + Vec2{drop * 0.5f, drop};
                canvas.polyline(wire, {0.0f, 0.0f, 0.0f, 0.45f}, 1.5f, false);
            } else {
                canvas.polyline(wire, hsv(hue, 0.55f, 0.5f + 0.5f * buzz, 0.22f + 0.7f * buzz), 1.2f, false);
            }
        }
    }
}

// --- Cymbal and hi-hat ---------------------------------------------------------------------------

namespace {
constexpr float kBronzeHue = 0.11f;
constexpr float kOpenMm = 0.25f; // a gap below this is half open: the cymbals beat against each other

const char* hiHatState(float gapMm) { return gapMm <= 0.0f ? "CLOSED" : gapMm < kOpenMm ? "HALF OPEN" : "OPEN"; }

// How far apart the cymbals are drawn: small gaps are what matter, so they are enlarged.
float gapShown(const NodeView& stop) {
    const float widest = std::max(0.1f, settingValue(stop, param::stop::Gap));
    return std::sqrt(std::clamp(stop.control[0] / widest, 0.0f, 1.0f));
}

// How hard the cymbals clash: 0..1.
float clashShown(const NodeView& stop) { return brightness(stop.level, 30.0f); }
} // namespace

// The bottom cymbal, seen beside the top one as far out as they are apart.
void InstrumentVisual::drawUnderCymbal(Canvas& canvas, const NodeView& stop, const Layout& layout) {
    const float apart = gapShown(stop);
    const Vec2 offset = Vec2{0.55f, 0.85f} * (2.0f + 30.0f * apart);
    const Vec2 c = layout.centre + offset;
    canvas.disc(c, layout.radius, hsv(kBronzeHue, 0.55f, 0.16f + 0.5f * clashShown(stop)));
    canvas.circle(c, layout.radius, hsv(kBronzeHue, 0.5f, 0.45f, 0.8f), 1.5f);
}

// The bell and the lathe grooves.
void InstrumentVisual::drawCymbalMarks(Canvas& canvas, const Layout& layout) {
    for (int i = 1; i <= 6; ++i)
        canvas.circle(layout.centre, layout.radius * (0.2f + 0.13f * static_cast<float>(i)), hsv(kBronzeHue, 0.4f, 1.0f, 0.06f), 1.0f);
    canvas.circle(layout.centre, layout.radius * 0.17f, hsv(kBronzeHue, 0.5f, 0.85f, 0.55f), 2.0f);
    canvas.disc(layout.centre, 5.0f, hsv(kBronzeHue, 0.3f, 0.7f)); // the rod
}

// A Rattle on a cymbal: the wash glints across it; the sizzle of a clash sparkles round the rim.
void InstrumentVisual::drawShimmer(Canvas& canvas, const InstrumentView& view, const NodeView& rattle, const Layout& layout) {
    const NodeView* source = view.node(rattle.hears);
    const bool clash = source != nullptr && source->type == NodeType::Stop;
    const float level = clash ? clashShown(*source) : brightness(rattle.level, 0.2f);
    const float hue = pitchHue(settingValue(rattle, param::rattle::Tone), 200.0f, 16000.0f);
    const int count = static_cast<int>(70.0f * level);
    for (int i = 0; i < count; ++i) {
        const float a = 2.0f * kPi * random();
        const float r = layout.radius * (clash ? 0.93f + 0.1f * random() : 0.2f + 0.78f * std::sqrt(random()));
        const Vec2 p = layout.centre + Vec2{std::sin(a), -std::cos(a)} * r;
        const float size = 2.0f + 4.0f * level * random();
        const Colour c = hsv(clash ? kBronzeHue : hue, clash ? 0.35f : 0.3f, 1.0f, 0.35f + 0.6f * level);
        canvas.line(p - Vec2{size, 0.0f}, p + Vec2{size, 0.0f}, c, 1.2f);
        canvas.line(p - Vec2{0.0f, size}, p + Vec2{0.0f, size}, c, 1.2f);
    }
}

// Where the bottom cymbal touches, and the rim held lavender while they are pressed together.
void InstrumentVisual::drawStopContact(Canvas& canvas, const InstrumentView& view, const NodeView& stop, const Layout& layout) {
    const float pressed = std::clamp(stop.control[1], 0.0f, 1.0f);
    const bool touching = stop.control[0] <= 0.0f;
    if (layout.cymbal && touching) {
        const Colour held = hsv(0.75f, 0.35f, 1.0f, 0.35f + 0.45f * pressed);
        canvas.circle(layout.centre, layout.radius - 3.0f, held, 4.0f + 6.0f * pressed);
    }
    const Vec2 at = stripPoint(view, layout, settingValue(stop, param::stop::Position));
    const float clash = clashShown(stop);
    canvas.disc(at, 5.0f + 5.0f * clash, hsv(kBronzeHue, 0.5f - 0.4f * clash, 0.6f + 0.4f * clash, 0.9f));
    canvas.circle(at, 9.0f + 6.0f * clash, hsv(touching ? 0.75f : kBronzeHue, 0.4f, 1.0f, 0.5f), 1.5f);
}

// The hi-hat from the side, between y `top` and `bottom` on the right of the screen.
void InstrumentVisual::drawHiHatSide(Canvas& canvas, const InstrumentView& view, const BodyView& body, const NodeView& stop,
                                     const NodeView* swing, const TouchPadState* touch, float top, float bottom) {
    if (bottom - top < 120.0f)
        return;
    if (!sideReady_) {
        sideShapes_.assign(static_cast<std::size_t>((kSlices + 1) * synth::kMaxModes), 0.0f);
        for (int i = 0; i <= kSlices; ++i)
            synth::modeShapesAt(NodeType::Cymbal, 2.0f * static_cast<float>(i) / kSlices - 1.0f,
                                &sideShapes_[static_cast<std::size_t>(i * synth::kMaxModes)]);
        sideReady_ = true;
    }
    const float x0 = kCardX, w = kCardW, cx = x0 + w / 2.0f;
    const float h = bottom - top;
    const float half = w * 0.42f;                  // half a cymbal
    const float yBottom = top + 34.0f + 0.36f * h; // the bottom cymbal's edge
    const float most = 0.22f * h;                  // widest gap shown
    const float apart = gapShown(stop);
    const float yTop = yBottom - 3.0f - most * apart;
    const float pressed = std::clamp(stop.control[1], 0.0f, 1.0f);
    const float clash = clashShown(stop);
    // Rocking on its clutch, the top cymbal's near (left) edge dips as it leans towards you. Only by
    // a degree or two: drawn as far down as it comes towards the bottom one, so it touches when they
    // touch.
    float tilt = 0.0f; // radians, as drawn
    if (swing != nullptr && stop.control[0] > 0.0f) {
        const float leanMm = swing->control[1] * param::swing::kShownTilt * kPi / 180.0f *
                             settingValue(*swing, param::swing::Radius) * 10.0f;
        const float share = std::clamp(leanMm / stop.control[0], -1.0f, 1.0f);
        tilt = std::atan(share * (yBottom - yTop) / half);
    }
    auto turned = [&](Vec2 p) { return Vec2{cx, yTop} + rotate(p - Vec2{cx, yTop}, -tilt); };
    rectangle(canvas, x0, top, w, h, {0.05f, 0.05f, 0.06f, 1.0f}, {1.0f, 1.0f, 1.0f, 0.25f}, 1.5f);
    const std::string state = std::string(hiHatState(stop.control[0])) + (std::abs(tilt) > 0.02f ? ", ROCKING" : "");
    canvas.text({cx, top + 16.0f}, 15.0f, {0.8f, 0.8f, 0.8f, 1.0f}, state.c_str());

    // Stand and rod.
    const float yFoot = bottom - 16.0f;
    const Colour steel{0.55f, 0.57f, 0.62f, 1.0f};
    canvas.line({cx, yBottom + 20.0f}, {cx - 45.0f, yFoot}, withAlpha(steel, 0.5f), 2.0f);
    canvas.line({cx, yBottom + 20.0f}, {cx + 45.0f, yFoot}, withAlpha(steel, 0.5f), 2.0f);
    canvas.line({cx, yTop - 26.0f}, {cx, yFoot - 6.0f}, steel, 2.5f);

    // The cymbals: a shallow dome, edges towards each other. The top one bends as it vibrates,
    // coloured as on the left.
    auto dome = [&](float u) { // 0 at the edge .. 1 at the middle
        const float bell = u > 0.82f ? 9.0f : 0.0f;
        return 7.0f * u + bell * std::min(1.0f, (u - 0.82f) * 12.0f);
    };
    const float reference = std::max(referenceSpeed(view, body), 1e-6f);
    Vec2 previous{};
    Colour previousColour{};
    for (int i = 0; i <= kSlices; ++i) {
        const float place = 2.0f * static_cast<float>(i) / kSlices - 1.0f;
        float speed = 0.0f;
        for (int k = 0; k < body.modes; ++k) {
            const auto m = static_cast<std::size_t>(k);
            speed += direction_[m] * body.amplitude[m] / reference * std::cos(phase_[m]) *
                     sideShapes_[static_cast<std::size_t>(i * synth::kMaxModes + k)];
        }
        const float u = 1.0f - std::abs(place);
        const float bend = std::clamp(speed / kFullBrightness, -1.0f, 1.0f) * 7.0f + 3.0f * pressed * (1.0f - u);
        const Vec2 p = turned({cx + place * half, yTop - dome(u) + bend});
        Colour c = fieldColour(speed);
        c = {std::max(c.r, 0.45f), std::max(c.g, 0.33f), std::max(c.b, 0.12f), 1.0f}; // bronze where it is still
        if (i > 0)
            canvas.line(previous, p, previousColour, 4.0f);
        previous = p;
        previousColour = c;
    }
    const Colour bronze = hsv(kBronzeHue, 0.6f, 0.5f + 0.5f * clash);
    for (int i = 0; i < 24; ++i) {
        const float a = static_cast<float>(i) / 24.0f, b = static_cast<float>(i + 1) / 24.0f;
        auto at = [&](float t) { // across the bottom cymbal, -1..1
            const float place = 2.0f * t - 1.0f;
            return Vec2{cx + place * half, yBottom + dome(1.0f - std::abs(place))};
        };
        canvas.line(at(a), at(b), bronze, 4.0f);
    }
    // Where the edges meet: held lavender when pressed, sparks when they clash.
    for (const float side : {-1.0f, 1.0f}) {
        const Vec2 edge{cx + side * half, (yTop + yBottom) / 2.0f};
        if (stop.control[0] <= 0.0f)
            canvas.disc(edge, 4.0f + 4.0f * pressed, hsv(0.75f, 0.35f, 1.0f, 0.5f + 0.4f * pressed));
        for (int s = 0; s < static_cast<int>(10.0f * clash); ++s) {
            const float a = 2.0f * kPi * random();
            const float r = 4.0f + 14.0f * clash * random();
            canvas.line(edge, edge + Vec2{std::cos(a), std::sin(a)} * r, hsv(kBronzeHue, 0.3f, 1.0f, 0.9f), 1.2f);
        }
    }

    // The pedal, with the foot resting on it: lifted as far as the finger is up the pedal part of
    // the strip, and falling back when let go.
    const NodeView* pedalNode = firstOfType(view, NodeType::Pedal);
    const float down = pedalNode != nullptr ? std::clamp(pedalNode->control[0], 0.0f, 1.0f) : 0.0f;
    const Vec2 heel{cx - 62.0f, yFoot}, toe{cx + 58.0f, yFoot - 30.0f * (1.0f - down)};
    canvas.line(heel, toe, {0.75f, 0.75f, 0.8f, 1.0f}, 6.0f);
    canvas.line({cx, yFoot - 6.0f}, toe, withAlpha(steel, 0.6f), 1.5f); // the chain
    canvas.disc(heel, 4.0f, steel);
    if (pedalNode != nullptr) // the foot, from the heel to the ball on the toe end
        canvas.line(heel + Vec2{8.0f, -7.0f}, toe + Vec2{-14.0f, -7.0f}, hsv(0.08f, 0.3f, 0.55f, 0.9f), 8.0f);

    // The pedal part of the strip: a gauge with the point where the cymbals meet.
    const float zone = pedalNode != nullptr ? settingValue(*pedalNode, param::pedal::Zone) : 1.0f / 3.0f;
    const float gx = x0 + 14.0f, gTop = yBottom + 10.0f, gBottom = yFoot;
    canvas.line({gx, gTop}, {gx, gBottom}, {1.0f, 1.0f, 1.0f, 0.25f}, 6.0f);
    const float meet = gTop + (gBottom - gTop) * 0.4f; // as the hi-hat links it: Down 0.4 is Open 0.6, just touching
    canvas.line({gx - 6.0f, meet}, {gx + 6.0f, meet}, hsv(0.75f, 0.35f, 1.0f, 0.8f), 1.5f);
    bool fingerShown = false;
    if (touch != nullptr)
        for (const auto& finger : touch->touches)
            if (finger.down && finger.position < zone) {
                const float y = gTop + (gBottom - gTop) * (1.0f - finger.position / zone);
                canvas.disc({gx, y}, 6.0f, hsv(0.12f, 0.55f, 1.0f, 0.95f));
                canvas.disc(toe + Vec2{-6.0f, -14.0f}, 7.0f, hsv(0.12f, 0.55f, 1.0f, 0.9f)); // lifting the foot
                fingerShown = true;
            }
    if (!fingerShown && down < 1.0f) // played by the sequencer, or falling back
        canvas.disc({gx, gTop + (gBottom - gTop) * down}, 5.0f, hsv(0.12f, 0.3f, 0.8f, 0.8f));
}

// How brightly a crash's bell glows, 0..1: full at kBellFull m/s, dark a little over a tenfold
// below, so the faint tap it gets from a hit out on the bow doesn't light it. (Not from its
// stick's settings, as for a body: the finger turns its stick into a feather away from the bell.)
float InstrumentVisual::bellGlow(const BodyView& bell) const {
    constexpr float kBellFull = 1.0f;
    float energy = 0.0f;
    for (int k = 0; k < bell.modes; ++k)
        energy += bell.amplitude[static_cast<std::size_t>(k)] * bell.amplitude[static_cast<std::size_t>(k)];
    const float speed = std::sqrt(energy);
    return speed > 0.0f ? std::clamp(1.0f + std::log10(speed / kBellFull) / 1.2f, 0.0f, 1.0f) : 0.0f;
}

// A crash's bell: gold in the middle of the cymbal, as bright as it rings, with rings spreading.
void InstrumentVisual::drawBell(Canvas& canvas, const BodyView& bell, const Layout& layout) {
    const float glow = bellGlow(bell);
    if (glow <= 0.0f)
        return;
    const float r = layout.radius * 0.17f;
    canvas.disc(layout.centre, r, hsv(kBronzeHue, 0.7f - 0.4f * glow, 0.3f + 0.7f * glow, 0.5f + 0.5f * glow));
    for (int i = 1; i <= 3; ++i)
        canvas.circle(layout.centre, r * (1.0f + 0.35f * static_cast<float>(i) * glow), hsv(kBronzeHue, 0.4f, 1.0f, 0.35f * glow / static_cast<float>(i)), 2.0f);
}

// A crash from the side, between y `top` and `bottom` on the right of the screen: on its stand,
// leaning towards you (on the left) or away as the Swing says.
void InstrumentVisual::drawCrashSide(Canvas& canvas, const InstrumentView& view, const BodyView& body, const BodyView* bell,
                                     const NodeView& swing, double seconds, float top, float bottom) {
    if (bottom - top < 120.0f)
        return;
    if (!sideReady_) {
        sideShapes_.assign(static_cast<std::size_t>((kSlices + 1) * synth::kMaxModes), 0.0f);
        for (int i = 0; i <= kSlices; ++i)
            synth::modeShapesAt(NodeType::Cymbal, 2.0f * static_cast<float>(i) / kSlices - 1.0f,
                                &sideShapes_[static_cast<std::size_t>(i * synth::kMaxModes)]);
        sideReady_ = true;
    }
    constexpr float kShown = 1.5f; // the lean is drawn this much larger than it is, to be seen
    const float degrees = swing.control[0] * param::swing::kShownTilt;
    tiltTrail_.emplace_back(seconds, degrees);
    tiltTrail_.erase(std::remove_if(tiltTrail_.begin(), tiltTrail_.end(), [&](const auto& t) { return seconds - t.first > 0.4; }),
                     tiltTrail_.end());

    const float x0 = kCardX, w = kCardW, cx = x0 + w / 2.0f + 8.0f;
    const float h = bottom - top;
    const float half = w * 0.4f;                    // half the cymbal
    const Vec2 pivot{cx, top + 40.0f + 0.3f * h};   // the top of the stand
    rectangle(canvas, x0, top, w, h, {0.05f, 0.05f, 0.06f, 1.0f}, {1.0f, 1.0f, 1.0f, 0.25f}, 1.5f);
    char label[32];
    if (std::abs(degrees) < 0.3f)
        std::snprintf(label, sizeof(label), "STILL");
    else
        std::snprintf(label, sizeof(label), "%.0f DEG %s", std::abs(degrees), degrees > 0.0f ? "TO YOU" : "AWAY");
    canvas.text({cx, top + 16.0f}, 15.0f, {0.8f, 0.8f, 0.8f, 1.0f}, label);
    canvas.text({x0 + 16.0f, pivot.y - 34.0f}, 11.0f, {0.6f, 0.6f, 0.6f, 1.0f}, "YOU");

    // The stand: tripod legs and the rod up to the tilter.
    const float yFoot = bottom - 16.0f;
    const Colour steel{0.55f, 0.57f, 0.62f, 1.0f};
    const Vec2 base{cx, yFoot - 50.0f};
    canvas.line(base, {cx - 50.0f, yFoot}, withAlpha(steel, 0.5f), 2.0f);
    canvas.line(base, {cx + 50.0f, yFoot}, withAlpha(steel, 0.5f), 2.0f);
    canvas.line(pivot + Vec2{0.0f, 4.0f}, {cx, yFoot - 6.0f}, steel, 2.5f);

    // The cymbal: a shallow dome with its bell, turned about the top of the stand. Leaning towards
    // you, its near (left) edge dips.
    auto dome = [](float u) { // 0 at the edge .. 1 at the middle
        const float bump = u > 0.8f ? 10.0f * std::min(1.0f, (u - 0.8f) * 10.0f) : 0.0f;
        return 6.0f * u + bump;
    };
    auto turned = [&](Vec2 local, float lean) { // local: from the pivot, unturned
        return pivot + rotate(local, -lean * kShown * kPi / 180.0f);
    };
    // Where it was a moment ago, fading.
    for (std::size_t t = 0; t + 1 < tiltTrail_.size(); t += 3) {
        const float age = static_cast<float>(seconds - tiltTrail_[t].first) / 0.4f;
        const Vec2 a = turned({-half, -dome(0.0f)}, tiltTrail_[t].second), b = turned({half, -dome(0.0f)}, tiltTrail_[t].second);
        canvas.line(a, b, hsv(kBronzeHue, 0.5f, 0.8f, 0.25f * (1.0f - age)), 2.0f);
    }
    const float reference = std::max(referenceSpeed(view, body), 1e-6f);
    Vec2 previous{};
    Colour previousColour{};
    for (int i = 0; i <= kSlices; ++i) {
        const float place = 2.0f * static_cast<float>(i) / kSlices - 1.0f;
        float speed = 0.0f;
        for (int k = 0; k < body.modes; ++k) {
            const auto m = static_cast<std::size_t>(k);
            speed += direction_[m] * body.amplitude[m] / reference * std::cos(phase_[m]) *
                     sideShapes_[static_cast<std::size_t>(i * synth::kMaxModes + k)];
        }
        const float u = 1.0f - std::abs(place);
        const float bend = std::clamp(speed / kFullBrightness, -1.0f, 1.0f) * 7.0f;
        const Vec2 p = turned({place * half, -dome(u) + bend}, degrees);
        Colour c = fieldColour(speed);
        c = {std::max(c.r, 0.45f), std::max(c.g, 0.33f), std::max(c.b, 0.12f), 1.0f}; // bronze where it is still
        if (i > 0)
            canvas.line(previous, p, previousColour, 4.0f);
        previous = p;
        previousColour = c;
    }
    // The bell glowing as it rings.
    if (bell != nullptr) {
        const float glow = bellGlow(*bell);
        if (glow > 0.0f)
            canvas.disc(turned({0.0f, -dome(1.0f)}, degrees), 5.0f + 7.0f * glow, hsv(kBronzeHue, 0.5f, 1.0f, 0.4f + 0.6f * glow));
    }

    // The sound beaming out of its face towards you: stronger the louder, and the more it faces you.
    const float loud = brightness(swing.level, 0.3f);
    const float facing = std::clamp(0.5f + degrees / 20.0f, 0.0f, 1.0f);
    if (loud > 0.0f) {
        const Vec2 face = turned({-0.5f * half, -dome(0.5f) - 6.0f}, degrees);
        const Vec2 out = rotate(Vec2{-0.45f, -1.0f}, -degrees * kShown * kPi / 180.0f);
        for (int i = 1; i <= 3; ++i) {
            const float r = 14.0f * static_cast<float>(i);
            const Vec2 c = face + out * r;
            const Vec2 across = perpendicular(out) * (6.0f + 5.0f * static_cast<float>(i));
            canvas.line(c - across, c + across, hsv(0.55f, 0.3f, 1.0f, loud * (0.25f + 0.75f * facing) / static_cast<float>(i)), 2.0f);
        }
    }

    // The stick, where the strip says, coming down on the near half; then lifting away.
    for (const Strike& s : strikes_) {
        const NodeView* n = view.node(s.striker);
        if (n == nullptr || n->touches != body.id)
            continue;
        const float t = static_cast<float>(seconds - s.at);
        if (t > 0.35f)
            continue;
        NodeView striker;
        striker.type = NodeType::Striker;
        striker.params = s.params;
        const float place = std::clamp(placeOf(view, settingValue(striker, param::striker::Position)), 0.0f, 1.0f);
        const Vec2 tip = turned({-place * half, -dome(1.0f - place) - 3.0f}, degrees);
        const float lift = t < 0.05f ? 0.0f : (t - 0.05f) * 90.0f;
        const Vec2 end = tip + Vec2{-0.5f, -1.0f} * (lift + 2.0f);
        canvas.line(end, end + Vec2{-0.55f, -1.0f} * 70.0f, hsv(0.08f, 0.5f, 0.75f, 1.0f - t / 0.35f), 5.0f);
        if (t < 0.12f)
            canvas.circle(tip, 6.0f + 60.0f * t, hsv(kBronzeHue, 0.2f, 1.0f, (1.0f - t / 0.12f) * s.velocity), 2.0f);
    }
    // The hand on it while the pad is pressed: on the bow when light, grabbing the edge when hard.
    for (int i = 0; i < view.nodeCount; ++i) {
        const NodeView& hand = view.nodes[static_cast<std::size_t>(i)];
        if (hand.type != NodeType::MutingHand || hand.touches != body.id)
            continue;
        const float amount = settingValue(hand, param::hand::Amount);
        if (amount <= 0.01f)
            continue;
        const float place = std::clamp(settingValue(hand, param::hand::Position), 0.0f, 1.0f);
        const Vec2 at = turned({-place * half, -dome(1.0f - place)}, degrees); // the near half, where it is struck
        canvas.disc(at, 6.0f + 10.0f * amount, withAlpha(kChokeColour, 0.35f + 0.5f * amount));
        if (place > 0.9f) // fingers under the edge too
            canvas.disc(at + Vec2{-4.0f, 8.0f}, 4.0f + 6.0f * amount, withAlpha(kChokeColour, 0.3f + 0.4f * amount));
    }

    // How far it leans: a needle on a scale, -kShownTilt .. kShownTilt.
    const float gy = yFoot - 4.0f, gx = x0 + 22.0f;
    canvas.line({gx - 12.0f, gy}, {gx + 12.0f, gy}, {1.0f, 1.0f, 1.0f, 0.25f}, 1.5f);
    const float a = std::clamp(swing.control[0], -1.0f, 1.0f) * 1.2f;
    canvas.line({gx, gy}, Vec2{gx, gy} + Vec2{-std::sin(a), -std::cos(a)} * 22.0f, hsv(kBronzeHue, 0.5f, 1.0f, 0.9f), 2.0f);
}

// A two-headed drum (a kick) from the side, between y `top` and `bottom` on the right of the screen:
// the batter head on the left with the pedal in front of it, the shell, the front head on the right.
void InstrumentVisual::drawKickSide(Canvas& canvas, const InstrumentView& view, const BodyView& batter,
                                    const BodyView& front, const Layout& layout, double seconds, float top, float bottom) {
    if (bottom - top < 150.0f)
        return;
    constexpr int kSide = 64; // slices across a diameter
    if (!kickReady_) {
        kickShapes_.assign(static_cast<std::size_t>((kSide + 1) * synth::kMaxModes), 0.0f);
        const int modes = synth::modeCount(NodeType::Head);
        for (int i = 0; i <= kSide; ++i) {
            const float place = 2.0f * static_cast<float>(i) / kSide - 1.0f; // -1 bottom .. 1 top
            for (int k = 0; k < modes && k < synth::kMaxModes; ++k) {
                const float side = place < 0.0f && synth::modeLines(NodeType::Head, k) % 2 == 1 ? -1.0f : 1.0f;
                kickShapes_[static_cast<std::size_t>(i * synth::kMaxModes + k)] =
                    side * synth::modeRadial(NodeType::Head, k, std::abs(place));
            }
        }
        kickReady_ = true;
    }
    const float x0 = kCardX, w = kCardW, h = bottom - top;
    rectangle(canvas, x0, top, w, h, {0.05f, 0.05f, 0.06f, 1.0f}, {1.0f, 1.0f, 1.0f, 0.25f}, 1.5f);

    // The pieces touching the batter head: the beater, the hand that buries it, the pillow.
    const NodeView* beater = nullptr;
    const NodeView* buried = nullptr;
    const NodeView* pillow = nullptr;
    for (int i = 0; i < view.nodeCount; ++i) {
        const NodeView& n = view.nodes[static_cast<std::size_t>(i)];
        if (n.touches != batter.id)
            continue;
        if (n.type == NodeType::Striker && beater == nullptr)
            beater = &n;
        else if (n.type == NodeType::MutingHand && settingValue(n, param::hand::Width) > 0.3f)
            pillow = &n;
        else if (n.type == NodeType::MutingHand)
            buried = &n;
    }
    const float bury = buried != nullptr ? std::clamp(settingValue(*buried, param::hand::Amount), 0.0f, 1.0f) : 0.0f;
    canvas.text({x0 + w / 2.0f, top + 16.0f}, 15.0f, {0.8f, 0.8f, 0.8f, 1.0f}, bury > 0.05f ? "BURIED" : "SIDE");

    // The drum: as tall as it is wide on the left, about 3/4 as deep.
    const float r = std::min({layout.radius * 0.5f, 0.34f * h, (w - 88.0f) / 1.5f});
    const float depth = 1.5f * r;
    const float xBatter = x0 + 74.0f, xFront = xBatter + depth;
    const float yc = top + 30.0f + (h - 30.0f - 26.0f) / 2.0f;
    const float yFloor = yc + r + 10.0f;
    const Colour wood = hsv(0.07f, 0.6f, 0.45f), hoop{0.55f, 0.57f, 0.62f, 1.0f};
    const float t = static_cast<float>(lastSeconds_);
    canvas.line({x0 + 8.0f, yFloor}, {x0 + w - 8.0f, yFloor}, {1.0f, 1.0f, 1.0f, 0.15f}, 1.0f);

    // The air inside, glowing with the shell's sound, rippling at its pitch.
    const NodeView* tube = firstOfType(view, NodeType::Tube);
    bool ported = false;
    if (tube != nullptr) {
        const float hz = settingValue(*tube, param::tube::Pitch);
        const float hue = pitchHue(hz);
        const float glow = brightness(tube->level, 2.0f);
        ported = settingValue(*tube, param::tube::Shape) > 0.5f;
        rectangle(canvas, xBatter, yc - r, depth, 2.0f * r, hsv(hue, 0.9f, 0.3f + 0.6f * glow, 0.5f * glow), {}, 0.0f);
        const float wobbleHz = kSlowMotionHz * std::sqrt(hz / 100.0f);
        for (int k = 1; k <= 3; ++k) {
            const float x = xBatter + depth * static_cast<float>(k) / 4.0f +
                            4.0f * glow * std::sin(2.0f * kPi * wobbleHz * static_cast<float>(k) * t);
            canvas.line({x, yc - r + 4.0f}, {x, yc + r - 4.0f}, hsv(hue, 0.4f, 1.0f, 0.08f + 0.5f * glow), 1.0f);
        }
    }

    // A head from the side: bending, coloured by how it moves (moving out of the drum is warm).
    auto drawHeadLine = [&](const BodyView& body, const std::array<float, synth::kMaxModes>& phases, float x,
                            float outwards, float reference, bool port) {
        Vec2 previous{};
        Colour previousColour{};
        for (int i = 0; i <= kSide; ++i) {
            const float place = 2.0f * static_cast<float>(i) / kSide - 1.0f;
            float speed = 0.0f;
            for (int k = 0; k < body.modes; ++k) {
                const auto m = static_cast<std::size_t>(k);
                const float way = &phases == &phase_ ? direction_[m] : 1.0f;
                speed += way * body.amplitude[m] / reference * std::cos(phases[m]) *
                         kickShapes_[static_cast<std::size_t>(i * synth::kMaxModes + k)];
            }
            const Vec2 p{x + outwards * 12.0f * std::tanh(1.5f * speed), yc - place * r};
            Colour c = fieldColour(outwards * speed);
            c = {std::max(c.r, 0.6f), std::max(c.g, 0.6f), std::max(c.b, 0.58f), 1.0f}; // a pale head where it is still
            const bool hole = port && place > -0.75f && place < -0.25f;
            if (i > 0 && !hole)
                canvas.line(previous, p, previousColour, 3.5f);
            previous = p;
            previousColour = c;
        }
        for (const float side : {-1.0f, 1.0f}) // the hoop
            canvas.line({x, yc + side * (r - 2.0f)}, {x, yc + side * (r + 6.0f)}, hoop, 6.0f);
    };
    const float reference = std::max(referenceSpeed(view, batter), 1e-6f);
    // The front head moves far less than the batter head: shown 4 x larger to be seen.
    drawHeadLine(front, frontPhase_, xFront, 1.0f, reference * 0.25f, ported);
    if (ported && tube != nullptr) { // air puffing out of the port
        const float glow = brightness(tube->level, 2.0f);
        const Vec2 port{xFront + 4.0f, yc + 0.5f * r};
        for (int k = 0; k < 3; ++k)
            canvas.circle(port, (0.12f + 0.08f * static_cast<float>(k)) * r * (0.6f + 0.6f * glow),
                          hsv(0.55f, 0.2f, 1.0f, 0.5f * glow / static_cast<float>(k + 1)), 1.5f);
    }
    // The shell.
    canvas.line({xBatter, yc - r}, {xFront, yc - r}, wood, 5.0f);
    canvas.line({xBatter, yc + r}, {xFront, yc + r}, wood, 5.0f);
    canvas.line({xFront - 10.0f, yc + r}, {xFront + 6.0f, yFloor}, withAlpha(hoop, 0.7f), 2.0f); // a spur
    // The pillow: resting on the bottom of the shell, against the batter head as far up as it reaches.
    if (pillow != nullptr) {
        const float amount = std::clamp(settingValue(*pillow, param::hand::Amount), 0.0f, 1.0f);
        const float reach = std::clamp(1.2f * settingValue(*pillow, param::hand::Width), 0.2f, 0.8f) * r;
        const Vec2 centre{xBatter + 4.0f + 0.4f * reach, yc + r - 0.5f * reach};
        const std::vector<Vec2> shape = superellipse(centre, {0.0f, -1.0f}, 0.5f * reach, 0.45f * reach + 6.0f, 2.5f);
        fan(canvas, centre, shape, hsv(0.75f, 0.15f, 0.85f, 0.25f + 0.5f * amount));
        canvas.polyline(shape, hsv(0.75f, 0.25f, 1.0f, 0.6f), 1.5f, true);
    }
    drawHeadLine(batter, phase_, xBatter, -1.0f, reference, false);

    // The pedal and beater. Where it lands: the strip from the centre of the head up towards the rim.
    if (beater == nullptr)
        return;
    const Strike* latest = nullptr;
    for (auto s = strikes_.rbegin(); s != strikes_.rend(); ++s)
        if (s->striker == beater->id) {
            latest = &*s;
            break;
        }
    NodeView struck;
    struck.type = NodeType::Striker;
    struck.params = bury > 0.05f || latest == nullptr ? beater->params : latest->params;
    const float place = std::clamp(placeOf(view, settingValue(struck, param::striker::Position)), -1.0f, 1.0f);
    const float hardness = settingValue(struck, param::striker::Hardness);
    const float ball = 8.0f + 6.0f * logPosition(settingValue(struck, param::striker::Weight), 10.0f, 200.0f);
    const Vec2 pivot{xBatter - 16.0f, yFloor - 8.0f};
    const Vec2 contact{xBatter - ball - 2.0f, yc - std::abs(place) * synth::kStripRadius * r};
    const Vec2 shaft = contact - pivot;
    const float length = std::sqrt(shaft.x * shaft.x + shaft.y * shaft.y);
    const float atHead = std::atan2(shaft.y, shaft.x);
    // Swung back after a strike over about 0.2 s; held against the head while buried.
    float back = 1.0f;
    if (latest != nullptr) {
        const float since = static_cast<float>(seconds - latest->at);
        const float u = std::clamp(since / 0.2f, 0.0f, 1.0f);
        back = u * u * (3.0f - 2.0f * u);
    }
    back *= 1.0f - std::clamp(bury * 4.0f, 0.0f, 1.0f);
    const float angle = atHead - 0.45f * back;
    const Vec2 head = pivot + Vec2{std::cos(angle), std::sin(angle)} * length;
    canvas.line(pivot, head, {0.75f, 0.75f, 0.8f, 1.0f}, 3.0f);
    const float hue = 0.07f + 0.5f * hardness;
    canvas.disc(head, ball, hsv(hue, 0.9f - 0.6f * hardness, 1.0f));
    canvas.circle(head, ball, hsv(hue, 0.9f, 0.35f), 1.5f);
    if (bury > 0.05f) // pressed in: the pressure colour
        canvas.circle(head, ball + 4.0f + 6.0f * bury, hsv(0.87f, 0.6f, 1.0f, 0.8f), 2.0f);
    // The footboard: down while the beater is forward.
    const Vec2 heel{x0 + 8.0f, yFloor}, toe{pivot.x + 4.0f, yFloor - 6.0f - 16.0f * back};
    canvas.line(heel, toe, {0.75f, 0.75f, 0.8f, 1.0f}, 5.0f);
    canvas.disc(pivot, 4.0f, hoop);
}

// A tambourine from above: the skin or the open ring, the frame, its slots and jingles, the hand.
void InstrumentVisual::drawTambourine(Canvas& canvas, Canvas& sideCanvas, const InstrumentView& view,
                                      const TouchPadState* touch, double seconds, float dt) {
    const JinglesView& j = view.jingles;
    const BodyView* body = view.bodyCount > 0 ? &view.bodies[0] : nullptr;
    const NodeView* bodyNode = body != nullptr ? view.node(body->id) : nullptr;
    const bool headed = body != nullptr && body->type == NodeType::Head;
    const int discs = std::min(kMaxJingles, 2 * j.slots * j.rows);

    // Flashes after clashes, how loud the jingles were lately, where the frame has been.
    float energy = 0.0f;
    for (int d = 0; d < kMaxJingles; ++d) {
        const auto k = static_cast<std::size_t>(d);
        flash_[k] = std::max(flash_[k] * std::exp(-8.0f * dt), j.hit[k]);
        energy += j.ring[k] * j.ring[k];
    }
    jinglePeak_ = std::max(energy, jinglePeak_ * std::pow(10.0f, -2.0f * dt)); // forgets at 20 dB a second
    frameTrail_.emplace_back(seconds, j.frame);
    std::erase_if(frameTrail_, [&](const auto& p) { return seconds - p.first > 0.3; });

    // Coming towards you, it looks larger.
    const float scale = 1.0f + 0.004f * std::clamp(j.frame, -60.0f, 60.0f);
    Layout layout;
    layout.centre = {285.0f, 240.0f};
    layout.radius = 150.0f * scale;
    layout.axis = {0.0f, -1.0f};
    layout.stripScale = layout.radius * synth::kStripRadius;
    const Vec2 centre = layout.centre;
    const float r = layout.radius, band = 16.0f * scale, discR = 15.0f * scale;
    const float knock = bodyNode != nullptr ? brightness(bodyNode->level, 2.0f) : 0.0f;
    const Colour frame = headed ? hsv(0.08f, 0.65f, 0.4f + 0.45f * knock) : hsv(0.99f, 0.75f, 0.32f + 0.5f * knock);

    // The decay ring: how far the jingles have died away.
    const float ringR = r + band + discR + 14.0f;
    canvas.circle(centre, ringR, {1.0f, 1.0f, 1.0f, 0.1f}, 4.0f);
    if (jinglePeak_ > 0.0f && energy > 0.0f) {
        const float left = std::clamp(1.0f + 10.0f * std::log10(energy / jinglePeak_) / 60.0f, 0.0f, 1.0f);
        std::vector<Vec2> arc;
        const int steps = std::max(2, static_cast<int>(120.0f * left));
        for (int i = 0; i <= steps; ++i)
            arc.push_back(around(centre, 2.0f * kPi * left * static_cast<float>(i) / static_cast<float>(steps), ringR));
        canvas.polyline(arc, hsv(0.33f * left, 0.9f, 1.0f), 4.0f, false);
    }

    // The headless one's handle, the skin, the frame.
    if (!headed) {
        const Vec2 a = around(centre, kPi - 0.2f, r), b = around(centre, kPi + 0.2f, r);
        const Vec2 handle[] = {a, b, b + Vec2{-6.0f * scale, 46.0f * scale}, a + Vec2{6.0f * scale, 46.0f * scale}};
        canvas.fill(handle, frame);
        canvas.polyline(handle, hsv(0.99f, 0.5f, 0.6f), 1.5f, true);
    }
    if (headed)
        drawHead(canvas, view, *body, layout);
    annulus(canvas, centre, r, r + band, frame);
    canvas.circle(centre, r, withAlpha(hsv(0.08f, 0.4f, 0.8f), 0.6f), 1.0f);
    canvas.circle(centre, r + band, withAlpha(hsv(0.08f, 0.4f, 0.8f), 0.6f), 1.0f);

    // The strip: from the middle out towards the rim.
    const Vec2 s0 = stripPoint(view, layout, 0.0f), s1 = stripPoint(view, layout, 1.0f);
    canvas.line(s0, s1, {1.0f, 1.0f, 1.0f, 0.3f}, 1.5f);
    canvas.disc(s0, 3.0f, {1.0f, 1.0f, 1.0f, 0.3f});
    canvas.disc(s1, 3.0f, {1.0f, 1.0f, 1.0f, 0.3f});

    // The jingles. The second row lies further away: drawn first, a little darker.
    const float t = static_cast<float>(seconds);
    for (int row = j.rows - 1; row >= 0; --row)
        for (int slot = 0; slot < j.slots; ++slot) {
            const float a = slotAngle(row, slot, j.slots);
            const Vec2 at = around(centre, a, r + 0.5f * band);
            const Vec2 along{std::cos(a), std::sin(a)}, out{std::sin(a), -std::cos(a)};
            const Vec2 cut[] = {at + along * (1.15f * discR) + out * (0.35f * band), at - along * (1.15f * discR) + out * (0.35f * band),
                                at - along * (1.15f * discR) - out * (0.35f * band), at + along * (1.15f * discR) - out * (0.35f * band)};
            canvas.fill(cut, {0.0f, 0.0f, 0.0f, 1.0f});
            for (int d = 1; d >= 0; --d) {
                const int index = (row * j.slots + slot) * 2 + d;
                if (index >= discs)
                    continue;
                const auto k = static_cast<std::size_t>(index);
                const float glow = brightness(j.ring[k], 0.6f);
                const float shade = row == 0 ? 1.0f : 0.8f;
                const float shiver = 1.5f * glow * std::sin(t * 37.0f + static_cast<float>(index) * 1.7f);
                const Vec2 c = at + along * ((d == 0 ? -2.0f : 2.0f) * scale + shiver);
                if (glow > 0.0f) // ringing: a halo
                    canvas.circle(c, discR + 3.0f + 6.0f * glow, withAlpha(metal(headed, 1.0f), 0.45f * glow), 1.5f);
                canvas.disc(c, discR, metal(headed, glow, shade));
                canvas.circle(c, discR, metal(headed, 0.0f, 0.5f * shade), 1.2f);
                canvas.circle(c, 0.5f * discR, withAlpha(metal(headed, std::min(1.0f, glow + 0.4f), shade), 0.8f), 1.0f); // its dome
                canvas.disc(c, 2.0f * scale, {0.05f, 0.05f, 0.05f, 1.0f}); // the pin
                if (j.choke > 0.02f)
                    canvas.disc(c, discR, withAlpha(kChokeColour, 0.5f * j.choke));
                const float flash = std::min(1.0f, flash_[k]);
                for (int ray = 0; ray < static_cast<int>(10.0f * flash); ++ray) { // a clash
                    const float angle = 2.0f * kPi * random();
                    const float length = discR + 4.0f + 14.0f * flash * random();
                    canvas.line(c, c + Vec2{std::cos(angle), std::sin(angle)} * length, withAlpha(metal(headed, 1.0f), 0.9f), 1.2f);
                }
            }
        }

    // The hand holding it at the bottom: fingers round the frame, the thumb on top.
    const Vec2 grip = around(centre, kPi, r + 0.5f * band);
    fan(canvas, grip + Vec2{0.0f, 8.0f * scale}, superellipse(grip + Vec2{0.0f, 8.0f * scale}, {1.0f, 0.0f}, 30.0f * scale, 16.0f * scale, 2.4f),
        withAlpha(kSkin, 0.95f));
    fan(canvas, grip + Vec2{0.0f, -10.0f * scale},
        superellipse(grip + Vec2{0.0f, -10.0f * scale}, {0.0f, -1.0f}, 14.0f * scale, 8.0f * scale, 2.0f), withAlpha(kSkin, 0.95f));
    if (j.choke > 0.02f) // pressing: the fingers close on the jingles
        canvas.circle(grip, 34.0f * scale + 10.0f * j.choke, withAlpha(kChokeColour, 0.8f * j.choke), 2.0f);

    drawScrape(canvas, view, layout, seconds);
    drawStrikes(canvas, view, layout, seconds);
    drawTambourineSide(sideCanvas, view, touch, seconds, kSideTop, kSideBottom);
}

// The tambourine from the side, between y `top` and `bottom` on the right of the screen. Its axis
// runs left to right, the way side motion moves it; the skin faces left, where the other hand hits.
void InstrumentVisual::drawTambourineSide(Canvas& canvas, const InstrumentView& view, const TouchPadState* touch,
                                          double seconds, float top, float bottom) {
    const float h = bottom - top;
    if (h < 150.0f)
        return;
    const JinglesView& j = view.jingles;
    const BodyView* body = view.bodyCount > 0 ? &view.bodies[0] : nullptr;
    const bool headed = body != nullptr && body->type == NodeType::Head;
    const int discs = std::min(kMaxJingles, 2 * j.slots * j.rows);
    const float x0 = kCardX, w = kCardW;
    rectangle(canvas, x0, top, w, h, {0.05f, 0.05f, 0.06f, 1.0f}, {1.0f, 1.0f, 1.0f, 0.25f}, 1.5f);
    canvas.text({x0 + w / 2.0f, top + 16.0f}, 15.0f, {0.8f, 0.8f, 0.8f, 1.0f}, j.choke > 0.05f ? "HELD" : "SHAKE");

    constexpr float kPixelsPerMm = 1.3f; // the motion, larger than life
    const float r = std::min(100.0f, 0.5f * (h - 124.0f));
    const float depth = j.rows > 1 ? 48.0f : 38.0f;
    const float cx = x0 + w / 2.0f, cy = top + 66.0f + r;
    auto placed = [&](float mm) { return std::clamp(cx + kPixelsPerMm * mm, x0 + depth / 2.0f + 6.0f, x0 + w - depth / 2.0f - 6.0f); };
    const float fx = placed(j.frame), hx = placed(j.hand);
    const Colour frame = headed ? hsv(0.08f, 0.65f, 0.45f) : hsv(0.99f, 0.75f, 0.38f);

    // The frame's acceleration: an arrow, and how many g.
    const float g = j.acceleration / 9.81f;
    char label[24];
    std::snprintf(label, sizeof(label), "%.1f g", std::abs(g));
    canvas.text({cx, top + 34.0f}, 12.0f, {0.6f, 0.6f, 0.6f, 1.0f}, label);
    const float arrow = std::clamp(g * 8.0f, -90.0f, 90.0f);
    if (std::abs(arrow) > 2.0f) {
        const float y = top + 48.0f, dir = arrow > 0.0f ? 1.0f : -1.0f;
        const Colour c = hsv(0.5f, 0.7f, 1.0f);
        canvas.line({cx, y}, {cx + arrow, y}, c, 3.0f);
        const Vec2 head[] = {{cx + arrow + dir * 8.0f, y}, {cx + arrow, y - 6.0f}, {cx + arrow, y + 6.0f}};
        canvas.fill(head, c);
    }

    // Where it was a moment ago: fading outlines.
    for (std::size_t i = 0; i + 1 < frameTrail_.size(); i += 4) {
        const float age = static_cast<float>(seconds - frameTrail_[i].first) / 0.3f;
        const float x = placed(frameTrail_[i].second);
        rectangle(canvas, x - depth / 2.0f, cy - r, depth, 2.0f * r, {}, withAlpha(frame, 0.5f * (1.0f - age)), 1.5f);
    }

    // The arm, from where the side motion puts the hand up to the frame it holds.
    const float wristY = bottom - 30.0f, gripY = cy + r + 8.0f;
    canvas.line({hx, wristY}, {fx, gripY + 6.0f}, kSkin, 14.0f);
    fan(canvas, {fx, gripY}, superellipse({fx, gripY}, {1.0f, 0.0f}, depth / 2.0f + 6.0f, 9.0f, 2.4f), kSkin);

    // The frame, its handle (headless) and the skin on the left face.
    rectangle(canvas, fx - depth / 2.0f, cy - r, depth, 2.0f * r, frame, hsv(0.08f, 0.4f, 0.8f, 0.7f), 1.5f);
    if (headed) {
        const float reference = std::max(referenceSpeed(view, *body), 1e-6f);
        const float speed = body->modes > 0 ? direction_[0] * body->amplitude[0] / reference * std::cos(phase_[0]) : 0.0f;
        const float bulge = 8.0f * std::tanh(1.5f * speed);
        std::vector<Vec2> skin;
        for (int i = 0; i <= 24; ++i) {
            const float u = 2.0f * static_cast<float>(i) / 24.0f - 1.0f;
            skin.push_back({fx - depth / 2.0f - bulge * (1.0f - u * u), cy + u * r});
        }
        Colour c = fieldColour(-speed);
        c = {std::max(c.r, 0.6f), std::max(c.g, 0.6f), std::max(c.b, 0.58f), 1.0f}; // a pale skin where it is still
        canvas.polyline(skin, c, 3.5f, false);
    }

    // The slots on the near side, the pin through each and its pair of discs, edge on.
    const float discH = 0.2f * r;
    for (int row = 0; row < j.rows; ++row) {
        const float rowX = fx + (static_cast<float>(row) - 0.5f * static_cast<float>(j.rows - 1)) * depth * 0.48f;
        const float length = depth * (j.rows > 1 ? 0.4f : 0.7f);
        for (int slot = 0; slot < j.slots; ++slot) {
            const float a = slotAngle(row, slot, j.slots);
            const float near = std::sin(a); // towards you
            if (near < 0.15f)
                continue;
            const float y = cy - std::cos(a) * r;
            const float tall = discH * (0.5f + 0.5f * near);
            rectangle(canvas, rowX - length / 2.0f - 3.0f, y - tall / 2.0f - 2.0f, length + 6.0f, tall + 4.0f, {0.0f, 0.0f, 0.0f, 1.0f}, {}, 0.0f);
            canvas.line({rowX - length / 2.0f - 3.0f, y}, {rowX + length / 2.0f + 3.0f, y}, {0.6f, 0.6f, 0.65f, 0.5f}, 1.0f);
            for (int d = 0; d < 2; ++d) {
                const int index = (row * j.slots + slot) * 2 + d;
                if (index >= discs)
                    continue;
                const auto k = static_cast<std::size_t>(index);
                const float x = rowX - length / 2.0f + std::clamp(j.place[k], 0.0f, 1.0f) * length;
                const float flash = std::min(1.0f, flash_[k]);
                const Colour c = flash > 0.3f ? Colour{1.0f, 1.0f, 1.0f, 1.0f} : metal(headed, brightness(j.ring[k], 0.6f));
                canvas.line({x, y - tall / 2.0f}, {x, y + tall / 2.0f}, c, 2.5f);
            }
            if (j.choke > 0.02f)
                rectangle(canvas, rowX - length / 2.0f - 3.0f, y - tall / 2.0f - 2.0f, length + 6.0f, tall + 4.0f,
                          withAlpha(kChokeColour, 0.5f * j.choke), {}, 0.0f);
        }
    }

    // The other hand, hitting the skin (or the frame) where the strip says, then going back.
    if (!strikes_.empty()) {
        const Strike& s = strikes_.back();
        const float since = static_cast<float>(seconds - s.at);
        if (since < 0.35f) {
            NodeView struck;
            struck.type = NodeType::Striker;
            struck.params = s.params;
            const float place = std::clamp(placeOf(view, settingValue(struck, param::striker::Position)), 0.0f, 1.0f);
            const float y = cy - place * synth::kStripRadius * r;
            const float face = fx - depth / 2.0f;
            const float u = since / 0.35f;
            const float back = 70.0f * u * (2.0f - u);
            const Vec2 palm{face - 10.0f - back, y};
            fan(canvas, palm, superellipse(palm, {0.0f, -1.0f}, 20.0f, 9.0f, 2.2f), withAlpha(kSkin, 1.0f - u));
            if (since < 0.15f)
                canvas.circle({face, y}, 6.0f + 120.0f * since, withAlpha(kSkin, (1.0f - since / 0.15f) * s.velocity), 2.0f);
        }
    }

    // The pad's side motion: a gauge.
    const NodeView* sideNode = firstOfType(view, NodeType::Side);
    const float side = touch != nullptr ? touch->side : sideNode != nullptr ? sideNode->control[0] : 0.0f;
    const float gy = bottom - 12.0f, gx0 = x0 + 14.0f, gx1 = x0 + w - 14.0f;
    canvas.line({gx0, gy}, {gx1, gy}, {1.0f, 1.0f, 1.0f, 0.25f}, 4.0f);
    canvas.line({cx, gy - 5.0f}, {cx, gy + 5.0f}, {1.0f, 1.0f, 1.0f, 0.4f}, 1.0f);
    canvas.disc({cx + std::clamp(side, -1.0f, 1.0f) * 0.5f * (gx1 - gx0), gy}, 5.0f, hsv(0.5f, 0.7f, 1.0f));
}

void InstrumentVisual::drawHand(Canvas& canvas, const InstrumentView& view, const NodeView& hand, const Layout& layout) {
    const bool force = hand.type == NodeType::ForceInput;
    const float position = settingValue(hand, force ? int{param::force::Position} : int{param::hand::Position});
    const float width = settingValue(hand, force ? int{param::force::Width} : int{param::hand::Width});
    const float amount = force ? (hand.touching ? 1.0f : 0.3f) : settingValue(hand, param::hand::Amount);
    if (amount <= 0.01f)
        return;
    const Vec2 at = stripPoint(view, layout, position);
    const float along = std::max(8.0f, width * layout.stripScale * 1.4f);
    const float across = along * 1.3f + 10.0f;
    const Colour colour = force ? hsv(0.45f, 0.6f, 1.0f) : hsv(0.75f, 0.25f, 0.9f);
    for (int layer = 0; layer < 4; ++layer) { // soft edges
        const float k = 1.0f - 0.2f * static_cast<float>(layer);
        fan(canvas, at, superellipse(at, layout.axis, along * k, across * k, 2.0f), withAlpha(colour, amount * 0.2f));
    }
}

// A scraper leaves a short streak behind it, brighter the faster and firmer it is dragged.
void InstrumentVisual::drawScrape(Canvas& canvas, const InstrumentView& view, const Layout& layout, double seconds) {
    constexpr double kTrailSeconds = 0.4;
    const NodeView* scraper = firstOfType(view, NodeType::Scraper);
    if (scraper == nullptr) {
        scrapeTrail_.clear();
        return;
    }
    const float drag = scraper->params[param::scraper::Drag];
    if (scraper->touching && drag > 0.01f && settingValue(*scraper, param::scraper::Level) > 0.0f)
        scrapeTrail_.push_back({seconds, stripPoint(view, layout, settingValue(*scraper, param::scraper::Position)), drag});
    std::erase_if(scrapeTrail_, [&](const ScrapeMark& m) { return seconds - m.at > kTrailSeconds || m.at > seconds; });
    const float width = std::max(4.0f, settingValue(*scraper, param::scraper::Width) * layout.stripScale);
    auto colour = [&](const ScrapeMark& m) {
        const auto fade = static_cast<float>(1.0 - (seconds - m.at) / kTrailSeconds);
        return hsv(0.08f, 0.75f, 1.0f, fade * (0.3f + 0.7f * m.drag));
    };
    for (std::size_t i = 1; i < scrapeTrail_.size(); ++i)
        canvas.line(scrapeTrail_[i - 1].point, scrapeTrail_[i].point, colour(scrapeTrail_[i]), width);
    if (!scrapeTrail_.empty() && seconds - scrapeTrail_.back().at < 0.05)
        canvas.disc(scrapeTrail_.back().point, 0.6f * width + 2.0f, colour(scrapeTrail_.back()));
}

void InstrumentVisual::drawPressure(Canvas& canvas, const InstrumentView& view, const Layout& layout) {
    (void)layout;
    const NodeView* pressure = firstOfType(view, NodeType::Pressure);
    if (pressure == nullptr || !haveStrike_ || pressure->control[0] <= 0.01f)
        return;
    const float p = pressure->control[0];
    for (int ring = 0; ring < 4; ++ring) {
        const float r = 10.0f + 45.0f * p * (1.0f - 0.2f * static_cast<float>(ring));
        canvas.disc(lastStrike_, r, hsv(0.87f, 0.75f, 1.0f, 0.1f + 0.1f * p));
    }
    canvas.circle(lastStrike_, 10.0f + 45.0f * p, hsv(0.87f, 0.6f, 1.0f, 0.8f), 2.0f);
}

void InstrumentVisual::drawStrikes(Canvas& canvas, const InstrumentView& view, const Layout& layout, double seconds) {
    for (const Strike& s : strikes_) {
        if (view.bodyCount > 0) // a stick on another body (a crash's bell) is not where its Position says
            if (const NodeView* n = view.node(s.striker); n != nullptr && n->touches != 0 && n->touches != view.bodies[0].id)
                continue;
        const float t = static_cast<float>(seconds - s.at);
        NodeView n;
        n.type = NodeType::Striker;
        n.params = s.params;
        const float hardness = settingValue(n, param::striker::Hardness);
        const float grams = settingValue(n, param::striker::Weight);
        const float position = settingValue(n, param::striker::Position);
        const float width = settingValue(n, param::striker::Width);
        const float damping = settingValue(n, param::striker::Damping);
        const float speed = settingValue(n, param::striker::Speed) * std::pow(s.velocity, 1.4f);

        // As the synthesizer does it: harder and narrower towards the rim.
        const Vec2 point = stripPoint(view, layout, position);
        const float place = placeOf(view, position);
        const float edge = settingValue(n, param::striker::Edge) * (std::min(1.0f, std::abs(place)) - 0.5f);
        const float hard = std::clamp(hardness + edge, 0.0f, 1.0f);
        const float footprint = std::max(0.0f, width * (1.0f - 2.0f * edge));

        if (&s == &strikes_.back()) {
            lastStrike_ = point;
            haveStrike_ = true;
        }
        const float fade = t < 0.3f ? 1.0f : std::max(0.0f, 1.0f - (t - 0.3f) / 0.4f);
        const float hue = 0.07f + 0.5f * hard;
        const Colour colour = hsv(hue, 0.9f - 0.6f * hard, 1.0f, 0.92f * fade);
        const float exponent = 2.2f - 1.5f * hard;
        const float heavy = logPosition(grams, 1.0f, 60.0f);
        const float across = 9.0f + 20.0f * heavy;
        const float along = std::clamp(footprint * layout.stripScale, 5.0f, 60.0f);
        const float tilt = 1.1f * edge * (place < 0.0f ? -1.0f : 1.0f);
        const Vec2 axis = rotate(layout.axis, tilt);

        // Impact flash, brighter and wider for a faster strike.
        if (t < 0.25f) {
            const float k = t / 0.25f;
            canvas.circle(point, 10.0f + (30.0f + 90.0f * s.velocity) * k, hsv(hue, 0.25f, 1.0f, (1.0f - k) * s.velocity), 3.0f);
        }
        // It bounces off when it soaks up little energy, and sinks in, blurred, when it soaks up a lot.
        const float bounce = t < 0.3f ? (1.0f - damping) * 45.0f * std::min(1.0f, s.velocity + 0.2f) *
                                            std::sin(kPi * t / 0.3f) * std::exp(-t * 4.0f)
                                      : 0.0f;
        const Vec2 lifted = point + Vec2{-0.3f * bounce, -bounce};
        const float grow = 1.0f + bounce / 120.0f;
        // Motion trail: longer for a faster strike.
        if (t < 0.15f) {
            const float k = 1.0f - t / 0.15f;
            const Vec2 back = Vec2{-0.42f, -1.0f} * (1.0f / std::sqrt(1.0f + 0.42f * 0.42f));
            const float length = 20.0f + 28.0f * speed;
            const Vec2 side = perpendicular(back) * (across * 0.7f);
            const Vec2 tail[] = {lifted + side, lifted - side, lifted + back * length};
            canvas.fill(tail, withAlpha(colour, 0.45f * k));
        }
        // Shadow where it touches.
        fan(canvas, point, superellipse(point, axis, along * (1.0f + bounce / 60.0f), across * (1.0f + bounce / 60.0f), 2.0f),
            {0.0f, 0.0f, 0.0f, 0.45f * fade});
        // Blur for damping.
        const int layers = static_cast<int>(std::lround(damping * 4.0f));
        for (int l = 1; l <= layers; ++l) {
            const float k = 1.0f + 0.16f * static_cast<float>(l);
            canvas.polyline(superellipse(lifted, axis, along * grow * k, across * grow * k, exponent), withAlpha(colour, 0.3f * fade / static_cast<float>(l)),
                            2.5f, true);
        }
        const std::vector<Vec2> shape = superellipse(lifted, axis, along * grow, across * grow, exponent);
        fan(canvas, lifted, shape, colour);
        canvas.polyline(shape, hsv(hue, 0.9f, 0.35f, fade), 1.0f + 3.0f * heavy, true);
    }
}

void InstrumentVisual::drawNoise(Canvas& canvas, const InstrumentView& view, float dt) {
    (void)view;
    for (Spark& s : sparks_) {
        if (s.position.x < 0.0f)
            s.position = lastStrike_;
        s.position = s.position + s.velocity * dt;
        s.velocity = s.velocity * std::pow(0.02f, dt);
        s.life -= dt;
        if (s.life <= 0.0f)
            continue;
        const float k = std::min(1.0f, s.life * 4.0f);
        const Colour c = hsv(s.hue, 0.6f, 1.0f, k);
        if (s.streak)
            canvas.line(s.position, s.position - s.velocity * 0.04f, c, 1.5f);
        else
            canvas.disc(s.position, 1.2f + 1.8f * k, c);
    }
    sparks_.erase(std::remove_if(sparks_.begin(), sparks_.end(), [](const Spark& s) { return s.life <= 0.0f; }), sparks_.end());
}

// The cards in a row (or rows of up to 3) across `band`, each drawn at full size and fitted into its cell.
void InstrumentVisual::drawCards(Canvas& screen, const InstrumentView& view, double seconds, Rect row) {
    (void)seconds;
    std::vector<const NodeView*> cards;
    for (int i = 0; i < view.nodeCount; ++i)
        if (isCard(view.nodes[static_cast<std::size_t>(i)].type))
            cards.push_back(&view.nodes[static_cast<std::size_t>(i)]);
    if (cards.empty() || row.h <= 0.0f)
        return;
    constexpr float kGap = 6.0f;
    const int columns = std::min(static_cast<int>(cards.size()), 3);
    const float cellW = cardWidth(row.w, columns);
    const float cellH = cellW * kCardH / kCardW;
    for (std::size_t k = 0; k < cards.size(); ++k) {
        const NodeView* card = cards[k];
        const int column = static_cast<int>(k) % columns, line = static_cast<int>(k) / columns;
        const int inLine = std::min(columns, static_cast<int>(cards.size()) - line * columns); // the last line may be short
        const float left = row.x + (row.w - static_cast<float>(inLine) * (cellW + kGap) + kGap) / 2.0f; // centred
        const Rect cell{left + static_cast<float>(column) * (cellW + kGap), row.y + kGap + static_cast<float>(line) * (cellH + kGap),
                        cellW, cellH};
        TransformCanvas canvas(screen, Rect{0.0f, 0.0f, kCardW, kCardH}, cell);
        canvas.setSmallestText(kSmallestText);
        const float h = kCardH, y = 0.0f;
        const float glow = brightness(card->level, 0.5f);
        const float x = 0.0f;
        const float graphX = x + 70.0f, graphW = kCardW - 82.0f;
        const float graphY = y + 10.0f, graphH = h - 20.0f;
        auto graph = [&](float u, float v) { return Vec2{graphX + u * graphW, graphY + (1.0f - v) * graphH}; };
        rectangle(canvas, x, y, kCardW, h, {0.05f, 0.05f, 0.06f, 1.0f}, {1.0f, 1.0f, 1.0f, 0.25f + 0.6f * glow}, 1.5f);
        const char* name = "";
        std::vector<Vec2> curve;
        Colour colour{1.0f, 1.0f, 1.0f, 1.0f};
        switch (card->type) {
        case NodeType::Filter: {
            name = "FILTER";
            const float cutoff = settingValue(*card, param::filter::Cutoff);
            const float r = settingValue(*card, param::filter::Resonance);
            const float q = 0.6f + 20.0f * r * r;
            const float shape = 2.0f * settingValue(*card, param::filter::Shape);
            const float low = std::max(0.0f, 1.0f - shape), high = std::max(0.0f, shape - 1.0f), band = 1.0f - low - high;
            colour = hsv(pitchHue(cutoff, 20.0f, 20000.0f), 0.8f, 0.6f + 0.4f * glow);
            for (int i = 0; i <= 48; ++i) {
                const float u = static_cast<float>(i) / 48.0f;
                const float w = 20.0f * std::pow(1000.0f, u) / cutoff;
                const float re = 1.0f - w * w, im = w / q; // 1 / (1 - w^2 + j w / q)
                const float d = re * re + im * im;
                // low = 1/D, band = (j w/q)/D, high = -w^2/D
                const float outRe = (low * re + band * (w / q) * im - high * w * w * re) / d;
                const float outIm = (-low * im + band * (w / q) * re + high * w * w * im) / d;
                const float db = 10.0f * std::log10(std::max(1e-6f, outRe * outRe + outIm * outIm));
                curve.push_back(graph(u, std::clamp((db + 36.0f) / 60.0f, 0.0f, 1.0f)));
            }
            break;
        }
        case NodeType::Drive: {
            name = "DRIVE";
            const float db = settingValue(*card, param::drive::Amount);
            const float g = std::pow(10.0f, db / 20.0f);
            colour = hsv(0.14f - 0.14f * std::clamp(db / 40.0f, 0.0f, 1.0f), 0.85f, 0.6f + 0.4f * glow);
            for (int i = 0; i <= 32; ++i) {
                const float u = static_cast<float>(i) / 32.0f;
                curve.push_back(graph(u, 0.5f + 0.5f * std::tanh(g * (2.0f * u - 1.0f)) / std::tanh(g)));
            }
            break;
        }
        case NodeType::Output: {
            name = "OUT";
            const float db = card->level > 0.0f ? 20.0f * std::log10(card->level) : -100.0f;
            const float filled = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
            constexpr int kSegments = 20;
            for (int i = 0; i < kSegments; ++i) { // green -> yellow -> red
                const float u = static_cast<float>(i) / kSegments;
                const bool lit = u < filled;
                const Colour c = hsv(0.33f * (1.0f - u), 0.9f, lit ? 1.0f : 0.18f);
                rectangle(canvas, graphX + u * graphW, graphY + graphH * 0.35f, graphW / kSegments - 2.0f, graphH * 0.45f, c, {}, 0.0f);
            }
            const float pan = std::clamp(settingValue(*card, param::output::Pan), -1.0f, 1.0f);
            const Vec2 mark{graphX + graphW * (0.5f + 0.5f * pan), graphY + graphH * 0.28f};
            const Vec2 arrow[] = {mark, mark + Vec2{-6.0f, -9.0f}, mark + Vec2{6.0f, -9.0f}};
            canvas.fill(arrow, {1.0f, 1.0f, 1.0f, 0.9f});
            break;
        }
        case NodeType::Lfo:
        case NodeType::Envelope:
        case NodeType::Random: {
            name = card->type == NodeType::Lfo ? "LFO" : card->type == NodeType::Envelope ? "ENV" : "RANDOM";
            colour = hsv(card->type == NodeType::Lfo ? 0.5f : card->type == NodeType::Envelope ? 0.3f : 0.9f, 0.7f, 1.0f);
            const float value = card->control[0];
            for (int i = 0; i <= 32 && card->type != NodeType::Random; ++i) {
                const float u = static_cast<float>(i) / 32.0f;
                const float v = card->type == NodeType::Lfo ? 0.5f + 0.5f * std::sin(2.0f * kPi * u)
                                                            : (u < 0.15f ? u / 0.15f : std::exp(-5.0f * (u - 0.15f)));
                curve.push_back(graph(u, v));
            }
            const float v = card->type == NodeType::Envelope ? value : 0.5f + 0.5f * value;
            canvas.line(graph(0.0f, v), graph(1.0f, v), withAlpha(colour, 0.35f), 1.0f);
            canvas.disc(graph(0.5f, v), 5.0f, colour);
            break;
        }
        default: break;
        }
        if (!curve.empty())
            canvas.polyline(curve, colour, 2.0f, false);
        canvas.text({x + 36.0f, y + h / 2.0f}, 15.0f, {0.75f, 0.75f, 0.75f, 1.0f}, name);
    }
}

// --- Sample pads --------------------------------------------------------------------------------

void InstrumentVisual::drawSample(Canvas& screen, const InstrumentView& view, const TouchPadState* touch, double seconds,
                                  Rect area) {
    (void)view;
    TransformCanvas canvas(screen, kSampleZone, {area.x, area.y + 22.0f, area.w, area.h - 22.0f});
    const float side = touch != nullptr ? touch->side : 0.0f;
    const bool held = touch != nullptr && touch->held;
    const float pressure = held ? touch->pressure : 0.0f;
    const Vec2 centre{kWidth / 2.0f + side * 90.0f, kHeight / 2.0f + 6.0f};
    const float halfW = 80.0f, halfH = 200.0f;
    const float tilt = side * 0.08f;
    auto at = [&](float u, float v) { // u, v: -1..1 across and up the box
        return centre + rotate(Vec2{u * halfW, -v * halfH}, tilt);
    };
    const std::vector<Vec2> box{at(-1, 1), at(1, 1), at(1, -1), at(-1, -1)};

    // Pressure: from deep blue through violet to red, brighter the harder.
    const Colour body = held ? hsv(0.66f + 0.34f * pressure, 0.85f, 0.25f + 0.6f * pressure) : hsv(0.62f, 0.5f, 0.1f);
    canvas.fill(box, body);
    const auto flash = static_cast<float>(seconds - hitAt_);
    if (flash < 0.3f)
        canvas.fill(box, {1.0f, 1.0f, 1.0f, (1.0f - flash / 0.3f) * hitVelocity_ * 0.8f});
    canvas.polyline(box, {1.0f, 1.0f, 1.0f, 0.9f}, 2.0f, true);

    if (touch != nullptr)
        for (const auto& finger : touch->touches) {
            if (!finger.down)
                continue;
            const Vec2 p = at(0.0f, 2.0f * finger.position - 1.0f);
            const float r = 10.0f + 30.0f * finger.size;
            const Colour c = finger.resting ? hsv(0.75f, 0.3f, 0.9f, 0.8f) : hsv(0.12f, 0.55f, 1.0f, 0.95f);
            canvas.disc(p, r, c);
            canvas.circle(p, r, {1.0f, 1.0f, 1.0f, 0.9f}, 1.5f);
        }
    // Side motion: an arrow the way the pad is pushed.
    if (std::abs(side) > 0.02f) {
        const float dir = side > 0.0f ? 1.0f : -1.0f;
        const Vec2 from{centre.x + dir * (halfW + 20.0f), centre.y};
        const Vec2 to{from.x + side * 120.0f, centre.y};
        const Colour c = hsv(0.5f, 0.7f, 1.0f);
        canvas.line(from, to, c, 4.0f);
        const Vec2 head[] = {to + Vec2{dir * 12.0f, 0.0f}, to + Vec2{0.0f, -9.0f}, to + Vec2{0.0f, 9.0f}};
        canvas.fill(head, c);
    }
}

} // namespace totem::app
