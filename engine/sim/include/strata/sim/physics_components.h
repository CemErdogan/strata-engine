#pragma once

#include <array>
#include <cstdint>

namespace strata::sim::physics {

enum class ShapeKind : std::uint32_t { circle = 0, box = 1 };

struct Body {
    ShapeKind shape = ShapeKind::box;
    float half_x = 0.5F;
    float half_y = 0.5F;
    float inverse_mass = 1.0F;
    float restitution = 0.0F;
    float friction = 0.5F;
};

struct WarmStart {
    std::uint32_t partner = 0;
    float normal_impulse = 0.0F;
    float tangent_impulse = 0.0F;
};

inline constexpr std::uint32_t warm_start_slots = 8;

struct ContactCache {
    std::uint32_t count = 0;
    std::array<WarmStart, warm_start_slots> slots{};
};

struct Settings {
    float gravity_x = 0.0F;
    float gravity_y = 20.0F;
    float world_width = 100.0F;
    float world_height = 100.0F;
    float max_grid_half_extent = 1.0F;
    std::uint32_t velocity_iterations = 8;
    std::uint32_t position_iterations = 3;
    float baumgarte = 0.2F;
    float penetration_slop = 0.01F;
    float contact_margin = 0.02F;
    float max_position_correction = 0.2F;
    float restitution_threshold = 1.0F;
};

inline constexpr float grid_cell_margin = 1.01F;

constexpr float grid_cell_size(const Settings& settings) noexcept {
    return (2.0F * settings.max_grid_half_extent + settings.contact_margin) * grid_cell_margin;
}

struct BodyStamp {
    std::uint64_t tick = 0;
};

struct ContactStamp {
    std::uint64_t tick = 0;
};

struct SolveStamp {
    std::uint64_t tick = 0;
};

}
