#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "strata/ecs/entity.h"
#include "strata/sim/color8.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/physics_layouts.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::samples::towers {

inline constexpr std::string_view scene_name = "rubble-towers";
inline constexpr std::uint32_t default_block_count = 4000;
inline constexpr std::uint32_t max_towers = 12;
inline constexpr std::uint32_t max_layers_limit = 40;
inline constexpr std::uint32_t projectile_cap = 240;
inline constexpr std::uint32_t launch_cooldown_ticks = 12;
inline constexpr std::uint32_t default_history_depth = 360;
inline constexpr std::uint32_t scripted_first_tick = 24;
inline constexpr std::uint32_t scripted_interval_ticks = 30;
inline constexpr float projectile_radius = 0.9F;
inline constexpr float projectile_density = 80.0F;
inline constexpr float in_motion_speed = 1.0F;
inline constexpr float displaced_distance = 1.5F;

inline constexpr std::array<sim::SceneParameter, 4> parameters = {{
    sim::SceneParameter{"scripted_launches", sim::ParameterKind::integer, 1.0, 0.0, 1.0},
    sim::SceneParameter{"launch_speed", sim::ParameterKind::real, 70.0, 20.0, 140.0},
    sim::SceneParameter{"gravity", sim::ParameterKind::real, 20.0, 5.0, 60.0},
    sim::SceneParameter{"tower_layers", sim::ParameterKind::integer, 34.0, 8.0, 40.0},
}};

struct TowerParameters {
    bool scripted = true;
    float launch_speed = 70.0F;
    float gravity = 20.0F;
    std::uint32_t max_layers = 34;
};

struct TowerInfo {
    float first_x = 0.0F;
    float half = 0.5F;
    float height = 0.0F;
    std::uint32_t columns = 0;
    std::uint32_t first_id = 0;
    std::uint32_t blocks = 0;
};

struct TowerPlan {
    std::uint32_t tower_count = 0;
    std::uint32_t block_count = 0;
    std::uint32_t first_projectile_id = 0;
    std::uint32_t scripted = 1;
    std::uint32_t scripted_shots = 0;
    float launcher_x = 0.0F;
    float launcher_y = 0.0F;
    float launch_speed = 70.0F;
    float ground_top = 0.0F;
    float column_gap = 0.0F;
    float layer_gap = 0.0F;
    std::array<TowerInfo, max_towers> towers{};
};

struct TowerTally {
    std::uint32_t launched = 0;
    std::uint32_t scripted_launched = 0;
    std::uint32_t seen_serial = 0;
    std::uint32_t next_allowed_tick = 0;
    std::uint32_t next_projectile_id = 0;
};

struct TowerLayout {
    sim::physics::PhysicsLayout physics;
    TowerPlan plan;
};

TowerLayout make_tower_layout(std::uint64_t seed, std::uint32_t block_count, const TowerParameters& parameters);
TowerParameters parameters_from_values(const std::vector<double>& values);

struct HomePosition {
    float x = 0.0F;
    float y = 0.0F;
    std::uint32_t tower = 0;
    std::uint32_t layer = 0;
};

bool home_position_of(const TowerPlan& plan, std::uint32_t logical_id, HomePosition& out) noexcept;

struct LaunchCommand {
    float x = 0.0F;
    float y = 0.0F;
    bool lob = false;
    std::uint32_t serial = 0;

    friend constexpr bool operator==(const LaunchCommand&, const LaunchCommand&) = default;
};

constexpr ecs::Entity control_entity() noexcept { return ecs::Entity{0, 0}; }

std::uint64_t encode_launch(const LaunchCommand& command, const sim::WorldExtent& extent) noexcept;
LaunchCommand decode_launch(std::uint64_t bits, const sim::WorldExtent& extent) noexcept;
sim::ComponentEdit launch_edit(std::uint64_t bits) noexcept;
std::uint64_t control_bits(const sim::SceneSimulation& simulation) noexcept;
std::uint32_t serial_of(std::uint64_t bits) noexcept;
sim::WorldExtent extent_of(const sim::SceneSimulation& simulation);
const TowerPlan* plan_of(const sim::SceneSimulation& simulation) noexcept;

struct Velocity2 {
    float x = 0.0F;
    float y = 0.0F;
};

Velocity2 aim_velocity(float from_x, float from_y, float to_x, float to_y, float speed, float gravity, bool lob) noexcept;

struct Summary {
    std::uint32_t blocks = 0;
    std::uint32_t blocks_in_motion = 0;
    std::uint32_t blocks_displaced = 0;
    std::uint32_t projectiles_alive = 0;
    std::uint32_t launched = 0;
    std::uint32_t scripted_launched = 0;
    std::uint32_t towers = 0;
    std::uint32_t towers_standing = 0;
    std::uint32_t bodies = 0;
    float max_block_speed = 0.0F;
    float max_block_displacement = 0.0F;
};

Summary summarize(const sim::SceneSimulation& simulation);

void setup_scene(sim::SceneSimulation& simulation);
void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out);
void collect_view_draw_list(const sim::SceneSimulation& simulation, const sim::DrawView& view, sim::DrawList& out);

}
