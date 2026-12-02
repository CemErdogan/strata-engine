#pragma once

#include <optional>

#include "strata/ecs/entity.h"
#include "strata/render/camera.h"
#include "strata/sim/draw_list.h"

namespace strata::studio {

struct ViewportMapping {
    float origin_x = 0.0F;
    float origin_y = 0.0F;
    float width = 1.0F;
    float height = 1.0F;
    unsigned target_width = 1;
    unsigned target_height = 1;
};

render::Point2 screen_to_target_pixel(const ViewportMapping& mapping, float screen_x, float screen_y) noexcept;
render::Point2 target_pixel_to_screen(const ViewportMapping& mapping, render::Point2 pixel) noexcept;

void pan_camera_by_screen_delta(render::Camera& camera, const ViewportMapping& mapping, float delta_x,
                                float delta_y) noexcept;
void zoom_camera_at_screen(render::Camera& camera, const ViewportMapping& mapping, float screen_x, float screen_y,
                           float wheel_notches) noexcept;

std::optional<ecs::Entity> pick_at_screen(const sim::DrawList& list, const render::Camera& camera,
                                          const ViewportMapping& mapping, float screen_x, float screen_y) noexcept;

}
