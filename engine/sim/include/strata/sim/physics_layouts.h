#pragma once

#include <cstdint>
#include <vector>

#include "strata/sim/physics_components.h"
#include "strata/sim/workload_components.h"

namespace strata::sim::physics {

struct BodySpec {
    workloads::LogicalId id;
    workloads::Position position;
    workloads::Velocity velocity;
    Body body;
    bool is_static = false;
};

struct PhysicsLayout {
    Settings settings;
    std::vector<BodySpec> bodies;
};

inline constexpr std::uint32_t pile_setup_system = 0xff03U;
inline constexpr std::uint32_t rubble_setup_system = 0xff04U;
inline constexpr float pile_max_half_extent = 0.9F;
inline constexpr float rubble_max_half_extent = 0.9F;

struct RubbleParameters {
    float gravity = 20.0F;
    float projectile_speed = 45.0F;
};

Body make_dynamic_body(ShapeKind shape, float half_x, float half_y, float density, float restitution, float friction);
Body make_static_box(float half_x, float half_y, float restitution, float friction);

PhysicsLayout make_pile_layout(std::uint64_t seed, std::uint32_t dynamic_count,
                               std::uint32_t changed_chunk_percent = workloads::all_chunks_changed_percent);
PhysicsLayout make_rubble_layout(std::uint64_t seed, std::uint32_t dynamic_count, const RubbleParameters& parameters);

std::uint32_t dynamic_body_count(const PhysicsLayout& layout) noexcept;

}
