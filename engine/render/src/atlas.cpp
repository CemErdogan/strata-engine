#include "strata/render/atlas.h"

#include <algorithm>

#include "strata/core/math_functions.h"

namespace strata::render {
namespace {

constexpr int samples_per_axis = 4;
constexpr float half_tile = static_cast<float>(Atlas::tile_size) * 0.5F;
constexpr float disc_radius = 16.5F;
constexpr float ring_outer_radius = 16.5F;
constexpr float ring_inner_radius = 14.0F;
constexpr float soft_dot_radius = 16.0F;
constexpr float shape_reach = 0.94F;
constexpr float large_disc_reach = 0.995F;
constexpr float dart_tail_fraction = 0.38F;
constexpr float kite_widest_fraction = 0.34F;
constexpr float chevron_notch_depth = 0.42F;

struct Placement {
    unsigned origin_x = 0;
    unsigned origin_y = 0;
    unsigned size = 0;
};

Placement placement_of(std::size_t index) noexcept {
    const std::size_t first_large = static_cast<std::size_t>(Tile::disc_large);
    if (index < first_large) {
        return Placement{static_cast<unsigned>(index % Atlas::columns) * Atlas::tile_size,
                         static_cast<unsigned>(index / Atlas::columns) * Atlas::tile_size, Atlas::tile_size};
    }
    const std::size_t slot = index - first_large;
    return Placement{static_cast<unsigned>(slot % Atlas::large_columns) * Atlas::large_tile_size,
                     Atlas::large_origin_y + static_cast<unsigned>(slot / Atlas::large_columns) * Atlas::large_tile_size,
                     Atlas::large_tile_size};
}

bool inside_disc(float x, float y) noexcept {
    const float dx = x - half_tile;
    const float dy = y - half_tile;
    return dx * dx + dy * dy <= disc_radius * disc_radius;
}

bool inside_ring(float x, float y) noexcept {
    const float dx = x - half_tile;
    const float dy = y - half_tile;
    const float distance_squared = dx * dx + dy * dy;
    return distance_squared <= ring_outer_radius * ring_outer_radius &&
           distance_squared >= ring_inner_radius * ring_inner_radius;
}

bool inside_arrow(float x, float y) noexcept {
    const bool shaft = x >= 3.0F && x <= 16.0F && y >= 12.5F && y <= 19.5F;
    const float head_progress = (29.0F - x) / 15.0F;
    const bool head = x >= 14.0F && x <= 29.0F && y >= 16.0F - 11.0F * head_progress &&
                      y <= 16.0F + 11.0F * head_progress;
    return shaft || head;
}

float along_tail_to_nose(float nx) noexcept {
    return (nx / shape_reach + 1.0F) * 0.5F;
}

float across(float ny) noexcept {
    const float value = ny / shape_reach;
    return value < 0.0F ? -value : value;
}

bool inside_unit_dart(float nx, float ny) noexcept {
    const float t = along_tail_to_nose(nx);
    const float w = across(ny);
    if (t < 0.0F || t > 1.0F) {
        return false;
    }
    if (t < dart_tail_fraction) {
        const float back = (dart_tail_fraction - t) / dart_tail_fraction;
        return w * w + back * back <= 1.0F;
    }
    return w <= (1.0F - t) / (1.0F - dart_tail_fraction);
}

bool inside_unit_kite(float nx, float ny) noexcept {
    const float t = along_tail_to_nose(nx);
    const float w = across(ny);
    if (t < 0.0F || t > 1.0F) {
        return false;
    }
    const float profile = t < kite_widest_fraction ? t / kite_widest_fraction
                                                   : (1.0F - t) / (1.0F - kite_widest_fraction);
    return w <= profile;
}

bool inside_unit_chevron(float nx, float ny) noexcept {
    const float t = along_tail_to_nose(nx);
    const float w = across(ny);
    if (t < 0.0F || t > 1.0F || w > 1.0F) {
        return false;
    }
    return w <= 1.0F - t && t >= chevron_notch_depth * (1.0F - w);
}

bool inside_unit_disc(float nx, float ny) noexcept {
    return nx * nx + ny * ny <= large_disc_reach * large_disc_reach;
}

bool inside_tile(Tile tile, float px, float py, float size) noexcept {
    const float half = size * 0.5F;
    const float nx = (px - half) / half;
    const float ny = (py - half) / half;
    switch (tile) {
    case Tile::disc:
        return inside_disc(px, py);
    case Tile::box:
        return true;
    case Tile::ring:
        return inside_ring(px, py);
    case Tile::arrow:
        return inside_arrow(px, py);
    case Tile::dart:
    case Tile::dart_large:
        return inside_unit_dart(nx, ny);
    case Tile::kite:
    case Tile::kite_large:
        return inside_unit_kite(nx, ny);
    case Tile::chevron:
    case Tile::chevron_large:
        return inside_unit_chevron(nx, ny);
    case Tile::disc_large:
        return inside_unit_disc(nx, ny);
    case Tile::soft_dot:
    case Tile::glow_large:
        return false;
    }
    return false;
}

float supersampled_coverage(Tile tile, unsigned x, unsigned y, unsigned size) noexcept {
    int hits = 0;
    for (int sample_y = 0; sample_y < samples_per_axis; ++sample_y) {
        for (int sample_x = 0; sample_x < samples_per_axis; ++sample_x) {
            const float px = static_cast<float>(x) + (static_cast<float>(sample_x) + 0.5F) /
                                                         static_cast<float>(samples_per_axis);
            const float py = static_cast<float>(y) + (static_cast<float>(sample_y) + 0.5F) /
                                                         static_cast<float>(samples_per_axis);
            hits += inside_tile(tile, px, py, static_cast<float>(size)) ? 1 : 0;
        }
    }
    return static_cast<float>(hits) / static_cast<float>(samples_per_axis * samples_per_axis);
}

float soft_falloff_coverage(unsigned x, unsigned y, unsigned size) noexcept {
    const float half = static_cast<float>(size) * 0.5F;
    const float radius = soft_dot_radius * static_cast<float>(size) / static_cast<float>(Atlas::tile_size);
    const float dx = static_cast<float>(x) + 0.5F - half;
    const float dy = static_cast<float>(y) + 0.5F - half;
    const float distance = core::math::sqrt(dx * dx + dy * dy);
    const float falloff = std::clamp(1.0F - distance / radius, 0.0F, 1.0F);
    return falloff * falloff;
}

float coverage_of(Tile tile, unsigned x, unsigned y, unsigned size) noexcept {
    const bool soft = tile == Tile::soft_dot || tile == Tile::glow_large;
    return soft ? soft_falloff_coverage(x, y, size) : supersampled_coverage(tile, x, y, size);
}

}

Atlas::Atlas() : pixels_(static_cast<std::size_t>(atlas_width) * atlas_height * 4, 0) {
    for (std::size_t index = 0; index < tile_count; ++index) {
        const Tile tile = static_cast<Tile>(index);
        const Placement placement = placement_of(index);
        for (unsigned y = 0; y < placement.size; ++y) {
            for (unsigned x = 0; x < placement.size; ++x) {
                const float coverage = coverage_of(tile, x, y, placement.size);
                const std::size_t offset =
                    (static_cast<std::size_t>(placement.origin_y + y) * atlas_width + placement.origin_x + x) * 4;
                pixels_[offset] = 255;
                pixels_[offset + 1] = 255;
                pixels_[offset + 2] = 255;
                pixels_[offset + 3] = static_cast<std::uint8_t>(coverage * 255.0F + 0.5F);
            }
        }
        const float left = static_cast<float>(placement.origin_x);
        const float top = static_cast<float>(placement.origin_y);
        const float size = static_cast<float>(placement.size);
        regions_[index] = TileRegion{left + 0.5F, top + 0.5F, left + size - 0.5F, top + size - 0.5F};
    }
    const TileRegion box = regions_[static_cast<std::size_t>(Tile::box)];
    const float center_u = (box.u_min + box.u_max) * 0.5F;
    const float center_v = (box.v_min + box.v_max) * 0.5F;
    solid_ = TileRegion{center_u, center_v, center_u, center_v};
}

}
