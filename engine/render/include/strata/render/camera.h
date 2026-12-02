#pragma once

namespace strata::render {

struct Camera {
    float center_x = 0.0F;
    float center_y = 0.0F;
    float scale = 1.0F;
};

struct Point2 {
    float x = 0.0F;
    float y = 0.0F;
};

Point2 world_to_pixel(const Camera& camera, Point2 world, unsigned target_width, unsigned target_height) noexcept;
Point2 pixel_to_world(const Camera& camera, Point2 pixel, unsigned target_width, unsigned target_height) noexcept;
Camera fit_camera(float extent_width, float extent_height, unsigned target_width, unsigned target_height,
                  float margin_fraction) noexcept;

inline constexpr float minimum_camera_scale = 0.02F;
inline constexpr float maximum_camera_scale = 64.0F;
inline constexpr float zoom_step_per_wheel_notch = 1.1F;

void pan_by_pixels(Camera& camera, float delta_x_pixels, float delta_y_pixels) noexcept;
void zoom_about_pixel(Camera& camera, Point2 pixel, float wheel_notches, unsigned target_width,
                      unsigned target_height) noexcept;

}
