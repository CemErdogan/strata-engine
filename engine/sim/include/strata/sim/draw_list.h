#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "strata/ecs/entity.h"
#include "strata/sim/color8.h"

namespace strata::sim {

enum class ShapeKind : std::uint8_t { circle, rectangle, dart, kite, chevron, ring, glow };

enum class DrawLayer : std::uint8_t { body, ground, glow, top };

struct DrawItem {
    float x = 0.0F;
    float y = 0.0F;
    float half_size = 1.0F;
    Color8 color;
    ShapeKind shape = ShapeKind::circle;
    ecs::Entity entity;
    float axis_x = 1.0F;
    float axis_y = 0.0F;
    DrawLayer layer = DrawLayer::body;
};

constexpr bool is_axis_aligned_square(const DrawItem& item) noexcept {
    return item.axis_x == 1.0F && item.axis_y == 0.0F;
}

constexpr DrawItem with_heading(DrawItem item, float unit_x, float unit_y, float width_ratio = 1.0F) noexcept {
    item.axis_x = unit_x * width_ratio;
    item.axis_y = unit_y * width_ratio;
    return item;
}

constexpr DrawItem with_layer(DrawItem item, DrawLayer layer) noexcept {
    item.layer = layer;
    return item;
}

constexpr DrawItem decoration(float x, float y, float half_size, Color8 color, ShapeKind shape,
                              DrawLayer layer = DrawLayer::ground) noexcept {
    DrawItem item;
    item.x = x;
    item.y = y;
    item.half_size = half_size;
    item.color = color;
    item.shape = shape;
    item.layer = layer;
    return item;
}

constexpr DrawItem ring_item(float x, float y, float radius, float band, Color8 color,
                             DrawLayer layer = DrawLayer::top) noexcept {
    DrawItem item = decoration(x, y, radius, color, ShapeKind::ring, layer);
    item.axis_x = radius > 0.0F ? band / radius : 1.0F;
    return item;
}

constexpr DrawItem bar_item(float from_x, float from_y, float unit_x, float unit_y, float length, float thickness,
                            Color8 color, DrawLayer layer = DrawLayer::top) noexcept {
    const float half_length = length * 0.5F;
    DrawItem item = decoration(from_x + unit_x * half_length, from_y + unit_y * half_length, half_length, color,
                               ShapeKind::rectangle, layer);
    const float ratio = half_length > 0.0F ? thickness * 0.5F / half_length : 1.0F;
    return with_heading(item, unit_x, unit_y, ratio);
}

struct DrawView {
    float min_x = 0.0F;
    float min_y = 0.0F;
    float max_x = 0.0F;
    float max_y = 0.0F;
    float pixels_per_unit = 1.0F;
};

struct DrawList {
    std::vector<DrawItem> items;
    std::size_t static_count = 0;
    std::size_t fixed_count = 0;
    std::uint64_t static_revision = 0;

    void clear() {
        items.clear();
        static_count = 0;
        fixed_count = 0;
        static_revision = 0;
    }
};

}
