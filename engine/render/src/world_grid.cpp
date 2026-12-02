#include "strata/render/world_grid.h"

#include <algorithm>
#include <cmath>

#include "strata/render/sprite_geometry.h"

namespace strata::render {
namespace {

constexpr Rgba minor_line{32, 38, 48, 255};
constexpr Rgba major_line{46, 55, 70, 255};
constexpr Rgba axis_x_line{150, 70, 66, 255};
constexpr Rgba axis_y_line{62, 140, 98, 255};
constexpr Rgba extent_line{74, 88, 112, 255};

float grid_step(const Camera& camera) {
    float step = 1.0F;
    while (step * camera.scale < minimum_grid_spacing_pixels) {
        step *= static_cast<float>(major_grid_interval);
    }
    return step;
}

Rgba line_color(long long index) {
    return index % major_grid_interval == 0 ? major_line : minor_line;
}

void append_vertical(std::vector<Vertex>& out, const TileRegion& solid, float x, float height, Rgba color) {
    const float pixel = std::round(x);
    append_axis_aligned_sprite(out, solid, Point2{pixel + 0.5F, height * 0.5F}, 0.5F, height * 0.5F, color);
}

void append_horizontal(std::vector<Vertex>& out, const TileRegion& solid, float y, float width, Rgba color) {
    const float pixel = std::round(y);
    append_axis_aligned_sprite(out, solid, Point2{width * 0.5F, pixel + 0.5F}, width * 0.5F, 0.5F, color);
}

}

void append_world_grid(const Atlas& atlas, const Camera& camera, unsigned target_width, unsigned target_height,
                       float extent_width, float extent_height, SpriteBatch& batch) {
    std::vector<Vertex>& out = batch.bucket(TextureId::atlas, Layer::grid);
    const TileRegion solid = atlas.solid();
    const float width = static_cast<float>(target_width);
    const float height = static_cast<float>(target_height);
    const float step = grid_step(camera);
    const Point2 origin = pixel_to_world(camera, Point2{0.0F, 0.0F}, target_width, target_height);
    const Point2 corner = pixel_to_world(camera, Point2{width, height}, target_width, target_height);
    const long long first_column = static_cast<long long>(std::ceil(origin.x / step));
    const long long last_column = static_cast<long long>(std::floor(corner.x / step));
    for (long long index = first_column; index <= last_column; ++index) {
        const Point2 pixel = world_to_pixel(camera, Point2{static_cast<float>(index) * step, 0.0F}, target_width,
                                            target_height);
        append_vertical(out, solid, pixel.x, height, index == 0 ? axis_y_line : line_color(index));
    }
    const long long first_row = static_cast<long long>(std::ceil(origin.y / step));
    const long long last_row = static_cast<long long>(std::floor(corner.y / step));
    for (long long index = first_row; index <= last_row; ++index) {
        const Point2 pixel = world_to_pixel(camera, Point2{0.0F, static_cast<float>(index) * step}, target_width,
                                            target_height);
        append_horizontal(out, solid, pixel.y, width, index == 0 ? axis_x_line : line_color(index));
    }
    const Point2 low = world_to_pixel(camera, Point2{0.0F, 0.0F}, target_width, target_height);
    const Point2 high = world_to_pixel(camera, Point2{extent_width, extent_height}, target_width, target_height);
    const float left = std::round(low.x);
    const float right = std::round(high.x);
    const float top = std::round(low.y);
    const float bottom = std::round(high.y);
    append_axis_aligned_sprite(out, solid, Point2{(left + right + 1.0F) * 0.5F, top + 0.5F},
                               (right - left + 1.0F) * 0.5F, 0.5F, extent_line);
    append_axis_aligned_sprite(out, solid, Point2{(left + right + 1.0F) * 0.5F, bottom + 0.5F},
                               (right - left + 1.0F) * 0.5F, 0.5F, extent_line);
    append_axis_aligned_sprite(out, solid, Point2{left + 0.5F, (top + bottom + 1.0F) * 0.5F}, 0.5F,
                               (bottom - top + 1.0F) * 0.5F, extent_line);
    append_axis_aligned_sprite(out, solid, Point2{right + 0.5F, (top + bottom + 1.0F) * 0.5F}, 0.5F,
                               (bottom - top + 1.0F) * 0.5F, extent_line);
}

}
