#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/world.h"
#include "strata/sim/physics_frame.h"
#include "strata/sim/physics_layouts.h"

namespace strata::sim {

struct PhysicsWorkspace {
    explicit PhysicsWorkspace(const physics::Settings& settings) : frame(settings) {}

    PhysicsWorkspace(const PhysicsWorkspace&) = delete;
    PhysicsWorkspace& operator=(const PhysicsWorkspace&) = delete;

    physics::PhysicsFrame frame;
    std::vector<std::vector<std::uint32_t>> dynamic_base;
    std::atomic<std::uint32_t> completion_cursor{0};
};

void register_physics_types(ecs::World& world, const physics::Settings& settings);
void create_physics_bodies(ecs::World& world, const physics::PhysicsLayout& layout);
void add_physics_systems(ecs::World& world, ecs::Scheduler& scheduler, PhysicsWorkspace& workspace,
                         core::MergeOrder order = core::build_merge_order,
                         core::ContactOrder contact_order = core::build_contact_order);

}
