#include "totem/app/RoomVisual.h"

#include "totem/app/DrumMachine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace totem::app {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kSlowSound = 8.0f;     // m/s: echo pulses run this fast, ~40 times slower than sound
constexpr double kRippleSeconds = 0.8;
constexpr float kRippleSpeed = 4.0f;   // m/s
constexpr Colour kListenerColour{0.92f, 0.92f, 0.95f, 1.0f};

RoomVec cross(RoomVec a, RoomVec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(RoomVec a, RoomVec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
RoomVec unit(RoomVec a) {
    const float l = length(a);
    return l > 1e-6f ? a * (1.0f / l) : RoomVec{0.0f, 0.0f, 1.0f};
}

Colour padColour(int pad, float alpha = 1.0f) { return hsv(static_cast<float>(pad) / kNumPads, 0.65f, 1.0f, alpha); }

// A fixed camera above and behind the listener's side of the room, a little to the left, fitted to
// `area` so the whole room (and whatever stands outside it) fills it.
class Camera {
public:
    Camera(const RoomSettings& room, const std::vector<RoomVec>& extra, Rect area) {
        const float size = std::max({room.width, room.depth, room.height});
        const float azimuth = -32.0f * kPi / 180.0f, elevation = 30.0f * kPi / 180.0f;
        target_ = {0.0f, 0.0f, room.height * 0.4f};
        const RoomVec back{std::sin(azimuth) * std::cos(elevation), -std::cos(azimuth) * std::cos(elevation), std::sin(elevation)};
        eye_ = target_ + back * (2.2f * size);
        forward_ = unit(target_ - eye_);
        right_ = unit(cross(forward_, {0.0f, 0.0f, 1.0f}));
        up_ = cross(right_, forward_);

        // Fit: the box's corners and the other points, as they come out at scale 1.
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        auto grow = [&](RoomVec p) {
            const Vec2 v = raw(p);
            x0 = std::min(x0, v.x);
            x1 = std::max(x1, v.x);
            y0 = std::min(y0, v.y);
            y1 = std::max(y1, v.y);
        };
        for (int c = 0; c < 8; ++c)
            grow(corner(room, c));
        for (const RoomVec& p : extra)
            grow(p);
        const float margin = 0.1f;
        scale_ = std::min(area.w * (1.0f - 2.0f * margin) / std::max(x1 - x0, 1e-4f),
                          area.h * (1.0f - 2.0f * margin) / std::max(y1 - y0, 1e-4f));
        offset_ = {area.x + area.w / 2.0f - scale_ * (x0 + x1) / 2.0f, area.y + area.h / 2.0f - scale_ * (y0 + y1) / 2.0f};
    }

    static RoomVec corner(const RoomSettings& room, int c) {
        return {(c & 1) ? room.width / 2.0f : -room.width / 2.0f, (c & 2) ? room.depth / 2.0f : -room.depth / 2.0f,
                (c & 4) ? room.height : 0.0f};
    }

    Vec2 at(RoomVec p) const { return offset_ + raw(p) * scale_; }
    float depth(RoomVec p) const { return dot(p - eye_, forward_); }
    // Pixels per metre at p.
    float pixels(RoomVec p) const { return scale_ / std::max(depth(p), 0.05f); }

private:
    Vec2 raw(RoomVec p) const {
        const RoomVec v = p - eye_;
        const float z = std::max(dot(v, forward_), 0.05f);
        return {dot(v, right_) / z, -dot(v, up_) / z};
    }

    RoomVec eye_, target_, forward_, right_, up_;
    float scale_ = 1.0f;
    Vec2 offset_{};
};

void dashed(Canvas& canvas, Vec2 a, Vec2 b, Colour colour, float width, float dash = 6.0f) {
    const Vec2 d = b - a;
    const float l = std::sqrt(d.x * d.x + d.y * d.y);
    const int n = std::max(1, static_cast<int>(l / dash));
    for (int i = 0; i < n; i += 2)
        canvas.line(a + d * (static_cast<float>(i) / static_cast<float>(n)),
                    a + d * (static_cast<float>(std::min(i + 1, n)) / static_cast<float>(n)), colour, width);
}

// A circle lying on a level plane (z), seen in perspective.
void flatCircle(Canvas& canvas, const Camera& camera, RoomVec centre, float radius, Colour colour, bool filled) {
    std::array<Vec2, 20> points{};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(points.size());
        points[i] = camera.at(centre + RoomVec{radius * std::cos(a), radius * std::sin(a), 0.0f});
    }
    if (filled)
        canvas.fill(points, colour);
    else
        canvas.polyline(points, colour, 1.0f, true);
}

} // namespace

void RoomVisual::draw(Canvas& canvas, const DrumMachine& machine, double seconds, Rect area, int focus) {
    const RoomSettings& room = machine.roomSettings();
    const RoomVec listener = room::listenerPlace(room);
    const RoomVec origin = room.allowOutside ? room.origin : room::keptInside(room, room.origin);

    // Strikes since last time: ripples, and the echo pulses of the pad shown on the left.
    if (focus == kShownPad)
        focus = machine.instrumentView().pad;
    const auto& hits = machine.padHits();
    for (int pad = 0; pad < kNumPads; ++pad) {
        const auto k = static_cast<std::size_t>(pad);
        if (started_ && hits[k].count != hits_[k]) {
            ripples_.push_back({pad, seconds, hits[k].velocity});
            if (pad == focus) {
                focusAt_ = seconds;
                focusVelocity_ = hits[k].velocity;
            }
        }
        hits_[k] = hits[k].count;
    }
    started_ = true;
    if (focus != focus_) {
        focus_ = focus;
        focusAt_ = -10.0;
    }
    std::erase_if(ripples_, [&](const Ripple& r) { return seconds - r.at > kRippleSeconds; });

    // The pads in the room, and where they are.
    std::array<RoomVec, kNumPads> places{};
    std::vector<RoomVec> extra{listener, origin};
    for (int pad = 0; pad < kNumPads; ++pad) {
        places[static_cast<std::size_t>(pad)] = room::padPlace(room, machine.padSettings(pad));
        if (machine.padSettings(pad).inRoom)
            extra.push_back(places[static_cast<std::size_t>(pad)]);
    }
    const Rect picture{area.x, area.y + 24.0f, area.w, area.h - 58.0f};
    const Camera camera(room, extra, picture);

    // The walls' colour: cool and bright when hard, warm when soft; more solid the livelier.
    const Colour wall = hsv(0.08f + 0.44f * room.tone, 0.55f - 0.25f * room.tone, 0.95f, 1.0f);
    const float solid = 0.35f + 0.6f * room.bounce;

    // Floor grid, every metre (every 2 m in a large room).
    const float step = std::max(room.width, room.depth) > 16.0f ? 2.0f : 1.0f;
    for (float x = 0.0f; x <= room.width / 2.0f; x += step)
        for (const float sx : {x, -x}) {
            canvas.line(camera.at({sx, -room.depth / 2.0f, 0.0f}), camera.at({sx, room.depth / 2.0f, 0.0f}),
                        withAlpha(wall, 0.1f), 1.0f);
            if (x == 0.0f)
                break;
        }
    for (float y = 0.0f; y <= room.depth / 2.0f; y += step)
        for (const float sy : {y, -y}) {
            canvas.line(camera.at({-room.width / 2.0f, sy, 0.0f}), camera.at({room.width / 2.0f, sy, 0.0f}),
                        withAlpha(wall, 0.1f), 1.0f);
            if (y == 0.0f)
                break;
        }

    // The box. Edges at the corner farthest away are dashed: they are behind.
    int far = 0;
    for (int c = 1; c < 8; ++c)
        if (camera.depth(Camera::corner(room, c)) > camera.depth(Camera::corner(room, far)))
            far = c;
    for (int a = 0; a < 8; ++a)
        for (int bit = 1; bit < 8; bit *= 2) {
            const int b = a | bit;
            if (b == a)
                continue;
            const Vec2 pa = camera.at(Camera::corner(room, a)), pb = camera.at(Camera::corner(room, b));
            if (a == far || b == far)
                dashed(canvas, pa, pb, withAlpha(wall, solid * 0.5f), 1.2f);
            else
                canvas.line(pa, pb, withAlpha(wall, solid), 1.8f);
        }

    // The echo paths of the pad shown on the left.
    const bool focusInRoom = focus >= 0 && focus < kNumPads && machine.padSettings(focus).inRoom;
    if (focusInRoom) {
        const RoomVec source = places[static_cast<std::size_t>(focus)];
        std::array<room::Path, 1 + room::kWalls> paths;
        const int count = room::paths(room, source, listener, paths);
        const float loudest = paths[0].gain > 0.0f ? paths[0].gain : 1.0f;
        const auto since = static_cast<float>(seconds - focusAt_);
        for (int i = count - 1; i >= 0; --i) {
            const room::Path& path = paths[static_cast<std::size_t>(i)];
            const float strength = std::clamp(path.gain / loudest, 0.0f, 1.0f);
            const Colour c = path.echo ? wall : kListenerColour;
            // Each echo goes from the pad to its wall, then on to the listener.
            const RoomVec bounce = path.echo ? room::bouncePoint(room, source, listener, i - 1) : listener;
            const float legA = length(bounce - source);
            const float alpha = 0.12f + 0.4f * strength;
            if (path.throughWall) {
                dashed(canvas, camera.at(source), camera.at(listener), withAlpha(hsv(0.0f, 0.5f, 1.0f), 0.7f), 1.5f);
            } else if (path.echo) {
                canvas.line(camera.at(source), camera.at(bounce), withAlpha(c, alpha), 1.0f);
                canvas.line(camera.at(bounce), camera.at(listener), withAlpha(c, alpha), 1.0f);
                canvas.disc(camera.at(bounce), 2.5f, withAlpha(c, 0.3f + 0.5f * strength));
            } else {
                canvas.line(camera.at(source), camera.at(listener), withAlpha(c, 0.25f + 0.4f * strength), 1.5f);
            }
            // The pulse: where the sound of the last strike has got to on this path.
            const float travelled = since * kSlowSound;
            if (travelled < path.distance && since >= 0.0f) {
                RoomVec p;
                if (!path.echo || travelled <= legA)
                    p = source + (bounce - source) * (travelled / std::max(legA, 1e-3f));
                else
                    p = bounce + (listener - bounce) * ((travelled - legA) / std::max(path.distance - legA, 1e-3f));
                const float r = 2.0f + 5.0f * std::sqrt(strength) * (0.4f + 0.6f * focusVelocity_);
                canvas.disc(camera.at(p), r, withAlpha(path.echo ? wall : padColour(focus), 0.9f));
            }
        }
    }

    // Everything standing in the room, the farthest first.
    struct Item {
        int kind = 0; // 0 pad, 1 listener, 2 origin
        int pad = 0;
        RoomVec place;
        float depth = 0.0f;
    };
    std::vector<Item> items;
    for (int pad = 0; pad < kNumPads; ++pad)
        if (machine.padSettings(pad).inRoom)
            items.push_back({0, pad, places[static_cast<std::size_t>(pad)], 0.0f});
    items.push_back({1, 0, listener, 0.0f});
    items.push_back({2, 0, origin, 0.0f});
    for (Item& item : items)
        item.depth = camera.depth(item.place);
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });

    for (const Item& item : items) {
        const RoomVec p = item.place;
        const RoomVec floor{p.x, p.y, 0.0f};
        const Vec2 at = camera.at(p);
        const float ppm = camera.pixels(p); // pixels per metre here
        if (item.kind == 2) { // the origin: a cross with its axes
            const float axis = 0.5f;
            canvas.line(at, camera.at(p + RoomVec{axis, 0.0f, 0.0f}), {0.95f, 0.3f, 0.3f, 0.9f}, 2.0f);
            canvas.line(at, camera.at(p + RoomVec{0.0f, axis, 0.0f}), {0.3f, 0.9f, 0.35f, 0.9f}, 2.0f);
            canvas.line(at, camera.at(p + RoomVec{0.0f, 0.0f, axis}), {0.35f, 0.55f, 1.0f, 0.9f}, 2.0f);
            canvas.circle(at, 4.0f, {1.0f, 1.0f, 1.0f, 0.8f}, 1.5f);
            continue;
        }
        // A line down to its shadow on the floor, so its height can be seen.
        const Colour colour = item.kind == 1 ? kListenerColour : padColour(item.pad);
        if (p.z > 0.0f) {
            flatCircle(canvas, camera, floor, 0.18f, withAlpha(colour, 0.25f), true);
            dashed(canvas, camera.at(floor), at, withAlpha(colour, 0.45f), 1.0f, 4.0f);
        }
        if (item.kind == 1) { // the listener: a head, its nose the way it faces
            const float facing = room.facing * kPi / 180.0f;
            const RoomVec ahead{std::sin(facing), std::cos(facing), 0.0f};
            const RoomVec side{std::cos(facing), -std::sin(facing), 0.0f};
            const float r = std::clamp(0.2f * ppm, 8.0f, 18.0f);
            const Vec2 nose[] = {camera.at(p + ahead * 0.32f), camera.at(p + side * 0.09f + ahead * 0.08f),
                                 camera.at(p - side * 0.09f + ahead * 0.08f)};
            canvas.fill(nose, colour);
            canvas.disc(camera.at(p + side * 0.12f), r * 0.35f, withAlpha(colour, 0.9f)); // ears
            canvas.disc(camera.at(p - side * 0.12f), r * 0.35f, withAlpha(colour, 0.9f));
            canvas.disc(at, r, {0.12f, 0.12f, 0.14f, 1.0f});
            canvas.circle(at, r, colour, 2.0f);
            canvas.text(at, r * 1.1f, colour, room.headphones ? "H" : "L");
            continue;
        }
        // A pad: its ripples, then its dot.
        for (const Ripple& ripple : ripples_) {
            if (ripple.pad != item.pad)
                continue;
            const auto t = static_cast<float>(seconds - ripple.at);
            const float fade = 1.0f - t / static_cast<float>(kRippleSeconds);
            canvas.circle(at, (0.15f + kRippleSpeed * t) * ppm, padColour(item.pad, fade * (0.3f + 0.7f * ripple.velocity)), 2.0f);
        }
        const float r = std::clamp(0.2f * ppm, 8.0f, 16.0f);
        canvas.disc(at, r, padColour(item.pad, item.pad == focus ? 1.0f : 0.8f));
        if (item.pad == focus)
            canvas.circle(at, r + 3.0f, {1.0f, 1.0f, 1.0f, 0.9f}, 1.5f);
        char label[4];
        std::snprintf(label, sizeof(label), "%d", item.pad + 1);
        canvas.text(at, r * 1.2f, {0.05f, 0.05f, 0.08f, 1.0f}, label);
    }

    // Words: what it is, how it is heard, its size and echo, and the pads heard dry.
    const Colour words{0.6f, 0.6f, 0.62f, 1.0f};
    canvas.text({area.x + 34.0f, area.y + 14.0f}, 16.0f, {0.55f, 0.55f, 0.55f, 1.0f}, "ROOM");
    canvas.text({area.x + area.w - 60.0f, area.y + 14.0f}, 13.0f, words, room.headphones ? "HEADPHONES" : "SPEAKERS");
    char line[64];
    std::snprintf(line, sizeof(line), "%.1f x %.1f x %.1f m   echo %.1f s", room.width, room.depth, room.height,
                  room::decaySeconds(room));
    canvas.text({area.x + area.w / 2.0f, area.y + area.h - 26.0f}, 13.0f, words, line);
    std::string dry;
    for (int pad = 0; pad < kNumPads; ++pad)
        if (!machine.padSettings(pad).inRoom)
            dry += (dry.empty() ? "DRY " : " ") + std::to_string(pad + 1);
    if (!dry.empty())
        canvas.text({area.x + area.w / 2.0f, area.y + area.h - 9.0f}, 12.0f, {0.45f, 0.45f, 0.47f, 1.0f}, dry.c_str());
}

} // namespace totem::app
