#pragma once

#include <vector>

#include "strata/render/atlas.h"
#include "strata/render/camera.h"
#include "strata/render/frame_target.h"
#include "strata/render/sprite_batch.h"

namespace strata::render {

struct DebugLine {
    Point2 from;
    Point2 to;
    Rgba color;
    bool arrow_head = false;
};

struct DebugOverlay {
    std::vector<DebugLine> lines;

    void clear() { lines.clear(); }
    bool empty() const noexcept { return lines.empty(); }

    void add_line(Point2 from, Point2 to, Rgba color) { lines.push_back(DebugLine{from, to, color, false}); }
    void add_arrow(Point2 from, Point2 to, Rgba color) { lines.push_back(DebugLine{from, to, color, true}); }
    void add_rectangle(Point2 low, Point2 high, Rgba color);
    void add_cross(Point2 center, float half_size, Rgba color);
};

inline constexpr float debug_line_thickness_pixels = 1.5F;
inline constexpr float debug_arrow_head_pixels = 10.0F;
inline constexpr float debug_arrow_minimum_length_pixels = 14.0F;

void append_overlay_geometry(const DebugOverlay& overlay, const Atlas& atlas, const Camera& camera,
                             unsigned target_width, unsigned target_height, SpriteBatch& batch);

}
