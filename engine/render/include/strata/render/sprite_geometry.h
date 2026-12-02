#pragma once

#include <vector>

#include "strata/render/atlas.h"
#include "strata/render/camera.h"
#include "strata/render/frame_target.h"
#include "strata/render/sprite_batch.h"

namespace strata::render {

void append_axis_aligned_sprite(std::vector<Vertex>& out, const TileRegion& region, Point2 center, float half_width,
                                float half_height, Rgba color);

void append_oriented_sprite(std::vector<Vertex>& out, const TileRegion& region, Point2 center, Point2 direction,
                            float half_length, float half_width, Rgba color);

void append_ring(std::vector<Vertex>& out, const TileRegion& solid, Point2 center, float radius, float band, Rgba color);

void append_segment(std::vector<Vertex>& out, const TileRegion& solid, Point2 from, Point2 to, float thickness,
                    Rgba color);

}
