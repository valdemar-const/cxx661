// Internal: triangle soup builder for flat-coloured 2D geometry. All
// coordinates are in layer units with the origin at the top-left corner and
// y growing downwards (ARINC 661 convention); the projection flips y.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "arinc661/core/types.h"

namespace arinc661::render {

struct PointF {
    float x{0};
    float y{0};
};

struct Vertex {
    float x{0};
    float y{0};
    float r{0};
    float g{0};
    float b{0};
    float a{0};
};

class MeshBuilder {
public:
    void clear() { vertices_.clear(); indices_.clear(); }
    [[nodiscard]] bool empty() const { return indices_.empty(); }
    [[nodiscard]] const std::vector<Vertex>& vertices() const { return vertices_; }
    /// Mutable access, for transforms applied after a subtree was painted.
    std::vector<Vertex>& vertices() { return vertices_; }
    [[nodiscard]] const std::vector<std::uint32_t>& indices() const { return indices_; }
    [[nodiscard]] std::size_t vertexCount() const { return vertices_.size(); }
    [[nodiscard]] std::size_t indexCount() const { return indices_.size(); }

    void triangle(PointF a, PointF b, PointF c, const Color& color);
    void quad(PointF a, PointF b, PointF c, PointF d, const Color& color);
    void rect(float x, float y, float w, float h, const Color& color);
    /// Rectangle outline of the given thickness (inside the rectangle).
    void rectOutline(float x, float y, float w, float h, float thickness, const Color& color);
    /// Dashed rectangle outline (placeholders / frames of unknown widgets).
    void dashedRectOutline(float x, float y, float w, float h, float thickness, float dash, const Color& color);
    void line(float x1, float y1, float x2, float y2, float width, const Color& color);
    void polyline(std::span<const PointF> points, bool closed, float width, const Color& color);
    /// Convex or star-shaped polygon (triangle fan from the first vertex).
    void polygon(std::span<const PointF> points, const Color& color);
    void ellipse(float cx, float cy, float rx, float ry, const Color& color, int segments = 48);
    void ellipseOutline(float cx, float cy, float rx, float ry, float width, const Color& color, int segments = 48);
    /// Arc: angles in degrees, counter-clockwise, 0 = east, 90 = north (up).
    /// `width` is the thickness of the outline (filled arcs ignore it).
    void arc(float cx, float cy, float rx, float ry, float startDeg, float endDeg, bool closed, bool filled,
             const Color& color, int segments = 48, float width = 20.0F);
    void roundedRect(float x, float y, float w, float h, float radius, const Color& color);
    void roundedRectOutline(float x, float y, float w, float h, float radius, float thickness, const Color& color);

private:
    std::uint32_t addVertex(float x, float y, const Color& color);

    std::vector<Vertex> vertices_;
    std::vector<std::uint32_t> indices_;
};

} // namespace arinc661::render
