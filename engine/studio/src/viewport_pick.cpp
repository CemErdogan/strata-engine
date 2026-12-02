#include "viewport_pick.h"

#include "strata/render/entity_picking.h"

namespace strata::studio {
namespace {

float horizontal_scale(const ViewportMapping& mapping) noexcept {
    return mapping.width > 0.0F ? static_cast<float>(mapping.target_width) / mapping.width : 1.0F;
}

float vertical_scale(const ViewportMapping& mapping) noexcept {
    return mapping.height > 0.0F ? static_cast<float>(mapping.target_height) / mapping.height : 1.0F;
}

}

render::Point2 screen_to_target_pixel(const ViewportMapping& mapping, float screen_x, float screen_y) noexcept {
    return render::Point2{(screen_x - mapping.origin_x) * horizontal_scale(mapping),
                          (screen_y - mapping.origin_y) * vertical_scale(mapping)};
}

render::Point2 target_pixel_to_screen(const ViewportMapping& mapping, render::Point2 pixel) noexcept {
    return render::Point2{mapping.origin_x + pixel.x / horizontal_scale(mapping),
                          mapping.origin_y + pixel.y / vertical_scale(mapping)};
}

void pan_camera_by_screen_delta(render::Camera& camera, const ViewportMapping& mapping, float delta_x,
                                float delta_y) noexcept {
    render::pan_by_pixels(camera, delta_x * horizontal_scale(mapping), delta_y * vertical_scale(mapping));
}

void zoom_camera_at_screen(render::Camera& camera, const ViewportMapping& mapping, float screen_x, float screen_y,
                           float wheel_notches) noexcept {
    render::zoom_about_pixel(camera, screen_to_target_pixel(mapping, screen_x, screen_y), wheel_notches,
                             mapping.target_width, mapping.target_height);
}

std::optional<ecs::Entity> pick_at_screen(const sim::DrawList& list, const render::Camera& camera,
                                          const ViewportMapping& mapping, float screen_x, float screen_y) noexcept {
    return render::pick_nearest(list, camera, screen_to_target_pixel(mapping, screen_x, screen_y),
                                mapping.target_width, mapping.target_height);
}

}
