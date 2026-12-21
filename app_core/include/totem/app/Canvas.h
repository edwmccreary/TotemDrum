#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace totem::app {

// Vector drawing, in screen pixels from the top left corner. Each app draws with its own
// graphics library behind this; the screens in app_core only describe shapes.

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, float k) { return {a.x * k, a.y * k}; }

struct Colour {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f; // 0..1
};

// Hue 0..1 goes round the colour circle: red, yellow, green, cyan, blue, violet and back to red.
inline Colour hsv(float hue, float saturation, float value, float alpha = 1.0f) {
    hue = (hue - std::floor(hue)) * 6.0f;
    saturation = std::clamp(saturation, 0.0f, 1.0f);
    value = std::clamp(value, 0.0f, 1.0f);
    auto channel = [&](float n) {
        const float k = std::fmod(n + hue, 6.0f);
        return value * (1.0f - saturation * std::clamp(std::min(k, 4.0f - k), 0.0f, 1.0f));
    };
    return {channel(5.0f), channel(3.0f), channel(1.0f), std::clamp(alpha, 0.0f, 1.0f)};
}

inline Colour withAlpha(Colour c, float alpha) {
    c.a = std::clamp(alpha, 0.0f, 1.0f);
    return c;
}

class Canvas {
public:
    virtual ~Canvas() = default;
    virtual void line(Vec2 a, Vec2 b, Colour colour, float width) = 0;
    virtual void polyline(std::span<const Vec2> points, Colour colour, float width, bool closed) = 0;
    virtual void fill(std::span<const Vec2> points, Colour colour) = 0; // a convex shape
    virtual void circle(Vec2 centre, float radius, Colour colour, float width) = 0;
    virtual void disc(Vec2 centre, float radius, Colour colour) = 0;
    // Triangles (three indices each into points) with a colour per point, blended in between.
    virtual void mesh(std::span<const Vec2> points, std::span<const Colour> colours,
                      std::span<const std::uint16_t> triangles) = 0;
    // `size` pixels high, centred on `centre`.
    virtual void text(Vec2 centre, float size, Colour colour, const char* text) = 0;
};

struct Rect {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    Vec2 centre() const { return {x + w / 2.0f, y + h / 2.0f}; }
};

// Draws on another canvas, moved and scaled: a point p lands at offset + p * scale there.
class TransformCanvas final : public Canvas {
public:
    TransformCanvas(Canvas& out, Vec2 offset, float scale) : out_(out), offset_(offset), scale_(scale) {}
    // `from` (in this canvas's own units) shown as large as fits in `to`, centred there.
    TransformCanvas(Canvas& out, Rect from, Rect to) : out_(out) {
        scale_ = std::min(to.w / std::max(from.w, 1e-3f), to.h / std::max(from.h, 1e-3f));
        offset_ = to.centre() - from.centre() * scale_;
    }

    float scale() const { return scale_; }
    void setSmallestText(float pixels) { smallestText_ = pixels; } // text never shrinks below this
    Vec2 at(Vec2 p) const { return offset_ + p * scale_; }

    void line(Vec2 a, Vec2 b, Colour colour, float width) override { out_.line(at(a), at(b), colour, width * scale_); }
    void polyline(std::span<const Vec2> points, Colour colour, float width, bool closed) override {
        out_.polyline(convert(points), colour, width * scale_, closed);
    }
    void fill(std::span<const Vec2> points, Colour colour) override { out_.fill(convert(points), colour); }
    void circle(Vec2 centre, float radius, Colour colour, float width) override {
        out_.circle(at(centre), radius * scale_, colour, width * scale_);
    }
    void disc(Vec2 centre, float radius, Colour colour) override { out_.disc(at(centre), radius * scale_, colour); }
    void mesh(std::span<const Vec2> points, std::span<const Colour> colours,
              std::span<const std::uint16_t> triangles) override {
        out_.mesh(convert(points), colours, triangles);
    }
    void text(Vec2 centre, float size, Colour colour, const char* text) override {
        out_.text(at(centre), std::max(size * scale_, std::min(size, smallestText_)), colour, text);
    }

private:
    std::span<const Vec2> convert(std::span<const Vec2> points) {
        points_.clear();
        for (const Vec2& p : points)
            points_.push_back(at(p));
        return points_;
    }

    Canvas& out_;
    Vec2 offset_;
    float scale_ = 1.0f;
    float smallestText_ = 0.0f;
    std::vector<Vec2> points_;
};

} // namespace totem::app
