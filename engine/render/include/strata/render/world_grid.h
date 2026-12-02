#pragma once

#include "strata/render/atlas.h"
#include "strata/render/camera.h"
#include "strata/render/sprite_batch.h"

namespace strata::render {

inline constexpr float minimum_grid_spacing_pixels = 12.0F;
inline constexpr int major_grid_interval = 8;

void append_world_grid(const Atlas& atlas, const Camera& camera, unsigned target_width, unsigned target_height,
                       float extent_width, float extent_height, SpriteBatch& batch);

}
