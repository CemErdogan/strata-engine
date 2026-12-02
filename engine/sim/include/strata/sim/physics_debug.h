#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "strata/core/vec2.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/world.h"
#include "strata/sim/physics_frame.h"
#include "strata/sim/scene_simulation.h"
#include "strata/sim/spatial_grid.h"

namespace strata::sim {

struct BodyBoundsView {
    ecs::Entity entity;
    std::uint32_t logical_id = 0;
    physics::ShapeKind shape = physics::ShapeKind::box;
    bool is_static = false;
    core::Vec2 center;
    core::Vec2 half;
};

struct BodyVelocityView {
    ecs::Entity entity;
    core::Vec2 position;
    core::Vec2 velocity;
};

struct GridCellView {
    std::uint32_t cell = 0;
    core::Vec2 min;
    core::Vec2 max;
    std::uint32_t item_count = 0;
};

struct ContactView {
    std::uint32_t logical_a = 0;
    std::uint32_t logical_b = 0;
    core::Vec2 point;
    core::Vec2 normal;
    float penetration = 0.0F;
    float normal_impulse = 0.0F;
    float tangent_impulse = 0.0F;
};

const physics::PhysicsFrame* scene_physics_frame(const SceneSimulation& simulation) noexcept;

void collect_body_bounds(const ecs::World& world, std::vector<BodyBoundsView>& out);
void collect_body_velocities(const ecs::World& world, std::vector<BodyVelocityView>& out);
void collect_occupied_grid_cells(const physics::PhysicsFrame& frame, std::vector<GridCellView>& out);
void collect_contacts(const physics::PhysicsFrame& frame, std::vector<ContactView>& out);

}
