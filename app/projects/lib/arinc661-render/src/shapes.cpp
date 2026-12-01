#include "shapes.h"

#include <algorithm>
#include <cmath>

namespace arinc661::render {

namespace {

constexpr float kPi = 3.14159265358979323846F;

PointF onEllipse(float cx, float cy, float rx, float ry, float degrees)
{
    const float rad = degrees * kPi / 180.0F;
    // y grows downwards: 90 degrees (north) is -y
    return {cx + rx * std::cos(rad), cy - ry * std::sin(rad)};
}

} // namespace

std::uint32_t MeshBuilder::addVertex(float x, float y, const Color& color)
{
    const auto rgba = color.rgba();
    vertices_.push_back(Vertex{x, y, rgba[0], rgba[1], rgba[2], rgba[3]});
    return static_cast<std::uint32_t>(vertices_.size() - 1);
}

void MeshBuilder::triangle(PointF a, PointF b, PointF c, const Color& color)
{
    const std::uint32_t i0 = addVertex(a.x, a.y, color);
    const std::uint32_t i1 = addVertex(b.x, b.y, color);
    const std::uint32_t i2 = addVertex(c.x, c.y, color);
    indices_.insert(indices_.end(), {i0, i1, i2});
}

void MeshBuilder::quad(PointF a, PointF b, PointF c, PointF d, const Color& color)
{
    const std::uint32_t i0 = addVertex(a.x, a.y, color);
    const std::uint32_t i1 = addVertex(b.x, b.y, color);
    const std::uint32_t i2 = addVertex(c.x, c.y, color);
    const std::uint32_t i3 = addVertex(d.x, d.y, color);
    indices_.insert(indices_.end(), {i0, i1, i2, i0, i2, i3});
}

void MeshBuilder::rect(float x, float y, float w, float h, const Color& color)
{
    if (w <= 0 || h <= 0) return;
    quad({x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, color);
}

void MeshBuilder::rectOutline(float x, float y, float w, float h, float thickness, const Color& color)
{
    if (w <= 0 || h <= 0 || thickness <= 0) return;
    const float t = std::min(thickness, std::min(w, h) / 2.0F);
    rect(x, y, w, t, color);             // top
    rect(x, y + h - t, w, t, color);     // bottom
    rect(x, y + t, t, h - 2 * t, color); // left
    rect(x + w - t, y + t, t, h - 2 * t, color); // right
}

void MeshBuilder::dashedRectOutline(float x, float y, float w, float h, float thickness, float dash,
                                    const Color& color)
{
    if (w <= 0 || h <= 0 || thickness <= 0 || dash <= 0) return;
    for (float px = x; px < x + w; px += 2 * dash) {
        rect(px, y, std::min(dash, x + w - px), thickness, color);
        rect(px, y + h - thickness, std::min(dash, x + w - px), thickness, color);
    }
    for (float py = y + dash; py < y + h - dash; py += 2 * dash) {
        rect(x, py, thickness, std::min(dash, y + h - dash - py), color);
        rect(x + w - thickness, py, thickness, std::min(dash, y + h - dash - py), color);
    }
}

void MeshBuilder::line(float x1, float y1, float x2, float y2, float width, const Color& color)
{
    const PointF pts[2] = {{x1, y1}, {x2, y2}};
    polyline(pts, false, width, color);
}

void MeshBuilder::polyline(std::span<const PointF> points, bool closed, float width, const Color& color)
{
    if (points.size() < 2 || width <= 0) return;
    const float half = width / 2.0F;
    const std::size_t n = points.size();
    const std::size_t segments = closed ? n : n - 1;
    for (std::size_t i = 0; i < segments; ++i) {
        const PointF a = points[i];
        const PointF b = points[(i + 1) % n];
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 1e-6F) continue;
        // normal of the segment, scaled to half the width
        const float nx = -dy / len * half;
        const float ny = dx / len * half;
        // extend the ends by half the width so that joins look connected
        const float ex = dx / len * half;
        const float ey = dy / len * half;
        quad({a.x - ex + nx, a.y - ey + ny}, {a.x - ex - nx, a.y - ey - ny}, {b.x + ex - nx, b.y + ey - ny},
             {b.x + ex + nx, b.y + ey + ny}, color);
    }
}

void MeshBuilder::polygon(std::span<const PointF> points, const Color& color)
{
    if (points.size() < 3) return;
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        triangle(points[0], points[i], points[i + 1], color);
    }
}

void MeshBuilder::ellipse(float cx, float cy, float rx, float ry, const Color& color, int segments)
{
    if (rx <= 0 || ry <= 0) return;
    for (int i = 0; i < segments; ++i) {
        const float a0 = 360.0F * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = 360.0F * static_cast<float>(i + 1) / static_cast<float>(segments);
        triangle({cx, cy}, onEllipse(cx, cy, rx, ry, a0), onEllipse(cx, cy, rx, ry, a1), color);
    }
}

void MeshBuilder::ellipseOutline(float cx, float cy, float rx, float ry, float width, const Color& color,
                                 int segments)
{
    if (rx <= 0 || ry <= 0) return;
    std::vector<PointF> pts;
    pts.reserve(static_cast<std::size_t>(segments));
    for (int i = 0; i < segments; ++i) {
        pts.push_back(onEllipse(cx, cy, rx, ry, 360.0F * static_cast<float>(i) / static_cast<float>(segments)));
    }
    polyline(pts, true, width, color);
}

void MeshBuilder::arc(float cx, float cy, float rx, float ry, float startDeg, float endDeg, bool closed, bool filled,
                      const Color& color, int segments, float width)
{
    if (rx <= 0 || ry <= 0) return;
    float sweep = endDeg - startDeg;
    while (sweep < 0) sweep += 360.0F;
    if (sweep > 360.0F) sweep = 360.0F;
    if (sweep < 1e-3F) return;
    const int steps = std::max(2, static_cast<int>(static_cast<float>(segments) * sweep / 360.0F));
    std::vector<PointF> pts;
    pts.reserve(static_cast<std::size_t>(steps) + 1);
    for (int i = 0; i <= steps; ++i) {
        pts.push_back(onEllipse(cx, cy, rx, ry, startDeg + sweep * static_cast<float>(i) / static_cast<float>(steps)));
    }
    if (filled) {
        if (closed) {
            // pie slice: centre + arc
            for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
                triangle({cx, cy}, pts[i], pts[i + 1], color);
            }
        } else {
            // chord: fan over the arc points
            polygon(pts, color);
        }
    } else {
        polyline(pts, false, width, color);
        if (closed) {
            line(cx, cy, pts.front().x, pts.front().y, width, color);
            line(cx, cy, pts.back().x, pts.back().y, width, color);
        }
    }
}

void MeshBuilder::roundedRect(float x, float y, float w, float h, float radius, const Color& color)
{
    if (w <= 0 || h <= 0) return;
    const float r = std::min({radius, w / 2.0F, h / 2.0F});
    if (r <= 0) {
        rect(x, y, w, h, color);
        return;
    }
    rect(x + r, y, w - 2 * r, h, color);
    rect(x, y + r, w, h - 2 * r, color);
    const PointF centres[4] = {{x + w - r, y + r}, {x + w - r, y + h - r}, {x + r, y + h - r}, {x + r, y + r}};
    const float starts[4] = {0.0F, 270.0F, 180.0F, 90.0F};
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i < 8; ++i) {
            const float a0 = starts[c] + 90.0F * static_cast<float>(i) / 8.0F;
            const float a1 = starts[c] + 90.0F * static_cast<float>(i + 1) / 8.0F;
            triangle(centres[c], onEllipse(centres[c].x, centres[c].y, r, r, a0),
                     onEllipse(centres[c].x, centres[c].y, r, r, a1), color);
        }
    }
}

void MeshBuilder::roundedRectOutline(float x, float y, float w, float h, float radius, float thickness,
                                     const Color& color)
{
    if (w <= 0 || h <= 0) return;
    const float r = std::min({radius, w / 2.0F, h / 2.0F});
    if (r <= 0) {
        rectOutline(x, y, w, h, thickness, color);
        return;
    }
    // outer filled rounded rectangle minus the inner one is not expressible in
    // a triangle soup without stencil; approximate with a thick outline path.
    std::vector<PointF> pts;
    const PointF centres[4] = {{x + w - r, y + r}, {x + w - r, y + h - r}, {x + r, y + h - r}, {x + r, y + r}};
    const float starts[4] = {0.0F, 270.0F, 180.0F, 90.0F};
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i <= 8; ++i) {
            pts.push_back(onEllipse(centres[c].x, centres[c].y, r, r, starts[c] + 90.0F * static_cast<float>(i) / 8.0F));
        }
    }
    polyline(pts, true, thickness, color);
}

} // namespace arinc661::render
