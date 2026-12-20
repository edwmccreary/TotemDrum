#pragma once

#include "totem/app/Canvas.h"

#include <imgui.h>

#include <algorithm>
#include <vector>

namespace totem::testapp {

// app::Canvas drawn with Dear ImGui: screen pixels -> window pixels at `origin`, `scale` each.
class ImGuiCanvas final : public app::Canvas {
public:
    ImGuiCanvas(ImDrawList& out, ImVec2 origin, float scale) : out_(out), origin_(origin), scale_(scale) {}

    void line(app::Vec2 a, app::Vec2 b, app::Colour colour, float width) override {
        out_.AddLine(at(a), at(b), col(colour), width * scale_);
    }
    void polyline(std::span<const app::Vec2> points, app::Colour colour, float width, bool closed) override {
        convert(points);
        out_.AddPolyline(points_.data(), static_cast<int>(points_.size()), col(colour),
                         closed ? ImDrawFlags_Closed : ImDrawFlags_None, width * scale_);
    }
    void fill(std::span<const app::Vec2> points, app::Colour colour) override {
        convert(points);
        out_.AddConvexPolyFilled(points_.data(), static_cast<int>(points_.size()), col(colour));
    }
    void circle(app::Vec2 centre, float radius, app::Colour colour, float width) override {
        out_.AddCircle(at(centre), radius * scale_, col(colour), 0, width * scale_);
    }
    void disc(app::Vec2 centre, float radius, app::Colour colour) override {
        out_.AddCircleFilled(at(centre), radius * scale_, col(colour));
    }
    void mesh(std::span<const app::Vec2> points, std::span<const app::Colour> colours,
              std::span<const std::uint16_t> triangles) override {
        if (points.empty() || triangles.empty())
            return;
        out_.PrimReserve(static_cast<int>(triangles.size()), static_cast<int>(points.size()));
        const auto base = static_cast<unsigned>(out_._VtxCurrentIdx); // after PrimReserve: it may start afresh
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        for (const std::uint16_t index : triangles)
            out_.PrimWriteIdx(static_cast<ImDrawIdx>(base + index));
        for (std::size_t i = 0; i < points.size(); ++i)
            out_.PrimWriteVtx(at(points[i]), uv, col(i < colours.size() ? colours[i] : app::Colour{}));
    }
    void text(app::Vec2 centre, float size, app::Colour colour, const char* text) override {
        ImFont* font = ImGui::GetFont();
        const float px = size * scale_;
        const ImVec2 extent = font->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
        const ImVec2 p = at(centre);
        out_.AddText(font, px, {p.x - extent.x / 2.0f, p.y - extent.y / 2.0f}, col(colour), text);
    }

private:
    ImVec2 at(app::Vec2 p) const { return {origin_.x + p.x * scale_, origin_.y + p.y * scale_}; }
    static ImU32 col(app::Colour c) {
        auto byte = [](float v) { return static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
        return IM_COL32(byte(c.r), byte(c.g), byte(c.b), byte(c.a));
    }
    void convert(std::span<const app::Vec2> points) {
        points_.clear();
        for (const app::Vec2& p : points)
            points_.push_back(at(p));
    }

    ImDrawList& out_;
    ImVec2 origin_;
    float scale_;
    std::vector<ImVec2> points_;
};

} // namespace totem::testapp
