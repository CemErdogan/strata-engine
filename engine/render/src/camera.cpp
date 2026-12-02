#include "strata/render/camera.h"

#include <algorithm>

#include "strata/core/math_functions.h"

namespace strata::render {

Point2 world_to_pixel(const Camera& camera, Point2 world, unsigned target_width, unsigned target_height) noexcept {
    return Point2{(world.x - camera.center_x) * camera.scale + static_cast<float>(target_width) * 0.5F,
                  (world.y - camera.center_y) * camera.scale + static_cast<float>(target_height) * 0.5F};
}

Point2 pixel_to_world(const Camera& camera, Point2 pixel, unsigned target_width, unsigned target_height) noexcept {
    return Point2{(pixel.x - static_cast<float>(target_width) * 0.5F) / camera.scale + camera.center_x,
                  (pixel.y - static_cast<float>(target_height) * 0.5F) / camera.scale + camera.center_y};
}

Camera fit_camera(float extent_width, float extent_height, unsigned target_width, unsigned target_height,
                  float margin_fraction) noexcept {
    const float usable = 1.0F - margin_fraction;
    const float scale_x = static_cast<float>(target_width) * usable / std::max(extent_width, 1.0F);
    const float scale_y = static_cast<float>(target_height) * usable / std::max(extent_height, 1.0F);
    return Camera{extent_width * 0.5F, extent_height * 0.5F, std::min(scale_x, scale_y)};
}

void pan_by_pixels(Camera& camera, float delta_x_pixels, float delta_y_pixels) noexcept {
    camera.center_x -= delta_x_pixels / camera.scale;
    camera.center_y -= delta_y_pixels / camera.scale;
}

void zoom_about_pixel(Camera& camera, Point2 pixel, float wheel_notches, unsigned target_width,
                      unsigned target_height) noexcept {
    const Point2 anchor = pixel_to_world(camera, pixel, target_width, target_height);
    camera.scale = std::clamp(camera.scale * core::math::pow(zoom_step_per_wheel_notch, wheel_notches),
                              minimum_camera_scale, maximum_camera_scale);
    const float cursor_x = pixel.x - static_cast<float>(target_width) * 0.5F;
    const float cursor_y = pixel.y - static_cast<float>(target_height) * 0.5F;
    camera.center_x = anchor.x - cursor_x / camera.scale;
    camera.center_y = anchor.y - cursor_y / camera.scale;
}

}
