#pragma once

#include <optional>

#include "strata/ecs/entity.h"
#include "strata/render/camera.h"
#include "strata/sim/draw_list.h"

namespace strata::render {

inline constexpr float pick_slop_pixels = 4.0F;

std::optional<ecs::Entity> pick_nearest(const sim::DrawList& list, const Camera& camera, Point2 cursor_pixel,
                                        unsigned target_width, unsigned target_height) noexcept;

}
