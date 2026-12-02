#pragma once

#include <algorithm>

#include "strata/render/camera.h"
#include "strata/sim/draw_list.h"

namespace strata::render {

inline constexpr float minimum_half_size_pixels = 1.5F;

inline float on_screen_half_size(const sim::DrawItem& item, const Camera& camera) noexcept {
    return std::max(item.half_size * camera.scale, minimum_half_size_pixels);
}

}
