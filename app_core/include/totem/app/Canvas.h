#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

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

} // namespace totem::app
