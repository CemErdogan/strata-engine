#include "strata/render/debug_overlay.h"

#include "strata/core/math_functions.h"
#include "strata/render/sprite_geometry.h"

namespace strata::render {

void DebugOverlay::add_rectangle(Point2 low, Point2 high, Rgba color) {
    const Point2 top_right{high.x, low.y};
    const Point2 bottom_left{low.x, high.y};
    add_line(low, top_right, color);
    add_line(top_right, high, color);
    add_line(high, bottom_left, color);
    add_line(bottom_left, low, color);
}

void DebugOverlay::add_cross(Point2 center, float half_size, Rgba color) {
    add_line(Point2{center.x - half_size, center.y}, Point2{center.x + half_size, center.y}, color);
    add_line(Point2{center.x, center.y - half_size}, Point2{center.x, center.y + half_size}, color);
}

void append_overlay_geometry(const DebugOverlay& overlay, const Atlas& atlas, const Camera& camera,
                             unsigned target_width, unsigned target_height, SpriteBatch& batch) {
    std::vector<Vertex>& out = batch.bucket(TextureId::atlas, Layer::overlay);
    out.reserve(out.size() + overlay.lines.size() * 6);
    const TileRegion solid = atlas.solid();
    const TileRegion arrow = atlas.region(Tile::arrow);
    for (const DebugLine& line : overlay.lines) {
        const Point2 from = world_to_pixel(camera, line.from, target_width, target_height);
        const Point2 to = world_to_pixel(camera, line.to, target_width, target_height);
        append_segment(out, solid, from, to, debug_line_thickness_pixels, line.color);
        if (!line.arrow_head) {
            continue;
        }
        const float dx = to.x - from.x;
        const float dy = to.y - from.y;
        const float length = core::math::sqrt(dx * dx + dy * dy);
        if (length < debug_arrow_minimum_length_pixels) {
            continue;
        }
        const Point2 direction{dx / length, dy / length};
        const float half = debug_arrow_head_pixels * 0.5F;
        const Point2 center{to.x - direction.x * half, to.y - direction.y * half};
        append_oriented_sprite(out, arrow, center, direction, half, half, line.color);
    }
}

}
