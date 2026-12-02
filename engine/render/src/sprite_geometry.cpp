#include "strata/render/sprite_geometry.h"

#include "strata/core/angle.h"
#include "strata/core/math_functions.h"

namespace strata::render {
namespace {

void append_quad(std::vector<Vertex>& out, const Vertex& top_left, const Vertex& top_right,
                 const Vertex& bottom_right, const Vertex& bottom_left) {
    out.push_back(top_left);
    out.push_back(top_right);
    out.push_back(bottom_right);
    out.push_back(top_left);
    out.push_back(bottom_right);
    out.push_back(bottom_left);
}

}

void append_axis_aligned_sprite(std::vector<Vertex>& out, const TileRegion& region, Point2 center, float half_width,
                                float half_height, Rgba color) {
    const float left = center.x - half_width;
    const float right = center.x + half_width;
    const float top = center.y - half_height;
    const float bottom = center.y + half_height;
    append_quad(out, Vertex{left, top, color, region.u_min, region.v_min},
                Vertex{right, top, color, region.u_max, region.v_min},
                Vertex{right, bottom, color, region.u_max, region.v_max},
                Vertex{left, bottom, color, region.u_min, region.v_max});
}

void append_oriented_sprite(std::vector<Vertex>& out, const TileRegion& region, Point2 center, Point2 direction,
                            float half_length, float half_width, Rgba color) {
    const float along_x = direction.x * half_length;
    const float along_y = direction.y * half_length;
    const float across_x = -direction.y * half_width;
    const float across_y = direction.x * half_width;
    append_quad(out, Vertex{center.x - along_x - across_x, center.y - along_y - across_y, color, region.u_min, region.v_min},
                Vertex{center.x + along_x - across_x, center.y + along_y - across_y, color, region.u_max, region.v_min},
                Vertex{center.x + along_x + across_x, center.y + along_y + across_y, color, region.u_max, region.v_max},
                Vertex{center.x - along_x + across_x, center.y - along_y + across_y, color, region.u_min, region.v_max});
}

namespace {

constexpr float pixels_per_ring_segment = 2.0F;
constexpr int minimum_ring_segments = 16;
constexpr int maximum_ring_segments = 128;

int ring_segments_for(float radius) noexcept {
    const float wanted = radius / pixels_per_ring_segment;
    if (wanted <= static_cast<float>(minimum_ring_segments)) {
        return minimum_ring_segments;
    }
    if (wanted >= static_cast<float>(maximum_ring_segments)) {
        return maximum_ring_segments;
    }
    return static_cast<int>(wanted);
}

}

void append_ring(std::vector<Vertex>& out, const TileRegion& solid, Point2 center, float radius, float band, Rgba color) {
    if (radius <= 0.0F || band <= 0.0F) {
        return;
    }
    const float inner = radius > band ? radius - band : 0.0F;
    const int segments = ring_segments_for(radius);
    const float step = core::tau / static_cast<float>(segments);
    const float step_cos = core::math::cos(step);
    const float step_sin = core::math::sin(step);
    float cos_a = 1.0F;
    float sin_a = 0.0F;
    const float u = solid.u_min;
    const float v = solid.v_min;
    for (int segment = 0; segment < segments; ++segment) {
        const bool last = segment + 1 == segments;
        const float cos_b = last ? 1.0F : cos_a * step_cos - sin_a * step_sin;
        const float sin_b = last ? 0.0F : sin_a * step_cos + cos_a * step_sin;
        const Vertex outer_a{center.x + cos_a * radius, center.y + sin_a * radius, color, u, v};
        const Vertex outer_b{center.x + cos_b * radius, center.y + sin_b * radius, color, u, v};
        const Vertex inner_b{center.x + cos_b * inner, center.y + sin_b * inner, color, u, v};
        const Vertex inner_a{center.x + cos_a * inner, center.y + sin_a * inner, color, u, v};
        append_quad(out, outer_a, outer_b, inner_b, inner_a);
        cos_a = cos_b;
        sin_a = sin_b;
    }
}

void append_segment(std::vector<Vertex>& out, const TileRegion& solid, Point2 from, Point2 to, float thickness,
                    Rgba color) {
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float length = core::math::sqrt(dx * dx + dy * dy);
    if (length <= 0.0F) {
        return;
    }
    const Point2 direction{dx / length, dy / length};
    const Point2 middle{(from.x + to.x) * 0.5F, (from.y + to.y) * 0.5F};
    append_oriented_sprite(out, solid, middle, direction, length * 0.5F, thickness * 0.5F, color);
}

}
