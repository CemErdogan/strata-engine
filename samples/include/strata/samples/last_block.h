#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "strata/ecs/entity.h"
#include "strata/samples/last_block_city.h"
#include "strata/samples/last_block_flow.h"
#include "strata/sim/color8.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::samples::block {

inline constexpr std::string_view scene_name = "last-block";
inline constexpr std::uint32_t default_entity_count = 0;
inline constexpr std::uint32_t maximum_stress_walkers = 1000000;
inline constexpr std::array<std::uint32_t, 5> horde_sizes = {200000, 300000, 400000, 500000, 1000000};
inline constexpr std::uint32_t walkers_per_budget = 200000;
inline constexpr std::uint32_t rewind_walker_limit = 400000;
inline constexpr std::uint32_t walker_kind_count = 3;
inline constexpr std::uint32_t tile_side = 32;
inline constexpr std::uint32_t tile_cell_count = tile_side * tile_side;
inline constexpr std::int32_t core_full_health = 3000;
inline constexpr float tick_seconds = 1.0F / 60.0F;

inline constexpr std::array<sim::SceneParameter, 12> parameters = {{
    sim::SceneParameter{"map_cells", sim::ParameterKind::integer, 192.0, 64.0, 1024.0},
    sim::SceneParameter{"block_min", sim::ParameterKind::integer, 6.0, 4.0, 12.0},
    sim::SceneParameter{"block_max", sim::ParameterKind::integer, 14.0, 8.0, 32.0},
    sim::SceneParameter{"gates", sim::ParameterKind::integer, 4.0, 3.0, 6.0},
    sim::SceneParameter{"wood_walls", sim::ParameterKind::integer, 32.0, 0.0, 128.0},
    sim::SceneParameter{"gunners", sim::ParameterKind::integer, 8.0, 0.0, 32.0},
    sim::SceneParameter{"autoplay", sim::ParameterKind::integer, 1.0, 0.0, 1.0},
    sim::SceneParameter{"wall_detour", sim::ParameterKind::integer, 0.0, 0.0, 60.0},
    sim::SceneParameter{"brick_walls", sim::ParameterKind::integer, 16.0, 0.0, 64.0},
    sim::SceneParameter{"rocketeers", sim::ParameterKind::integer, 4.0, 0.0, 16.0},
    sim::SceneParameter{"patience", sim::ParameterKind::integer, 20.0, 0.0, 120.0},
    sim::SceneParameter{"entrances", sim::ParameterKind::integer, 1.0, 1.0, 3.0},
}};

struct WalkerDefinition {
    std::string_view name;
    float speed = 0.0F;
    float radius = 0.0F;
    std::int32_t health = 0;
    std::int32_t core_damage = 0;
    std::int32_t wall_damage = 0;
    sim::Color8 color;
};

inline constexpr std::array<WalkerDefinition, walker_kind_count> walker_definitions = {{
    WalkerDefinition{"Drifter", 11.0F, 0.6F, 100, 10, 2, sim::Color8{255, 146, 70, 255}},
    WalkerDefinition{"Sprinter", 19.0F, 0.45F, 45, 6, 1, sim::Color8{255, 228, 120, 255}},
    WalkerDefinition{"Breaker", 7.0F, 1.0F, 420, 40, 14, sim::Color8{255, 66, 116, 255}},
}};

inline constexpr std::uint32_t unit_kind_count = 2;
inline constexpr std::uint32_t gunner_kind = 0;
inline constexpr std::uint32_t rocketeer_kind = 1;
inline constexpr std::uint32_t maximum_wall_span = 6;
inline constexpr std::uint32_t redeploy_ticks = 150;
inline constexpr std::uint32_t retarget_period = 8;
inline constexpr std::uint32_t attack_period = 20;
inline constexpr std::uint32_t flash_ticks = 4;
inline constexpr std::uint32_t wall_kind_count = 2;
inline constexpr std::uint32_t wood_wall_kind = 0;
inline constexpr std::uint32_t brick_wall_kind = 1;

struct WallDefinition {
    std::string_view name;
    std::int32_t health = 0;
    sim::Color8 color;
    sim::Color8 hurt_color;
};

inline constexpr std::array<WallDefinition, wall_kind_count> wall_definitions = {{
    WallDefinition{"Wood", 400, sim::Color8{168, 122, 74, 255}, sim::Color8{98, 72, 50, 255}},
    WallDefinition{"Brick", 1200, sim::Color8{170, 86, 68, 255}, sim::Color8{104, 58, 52, 255}},
}};

inline constexpr std::uint32_t horde_call_per_gate = 250;
inline constexpr std::uint32_t spawn_point_limit = 10;
inline constexpr std::uint32_t spawn_area_reach = 2;
inline constexpr std::uint32_t spawn_core_distance = 12;
inline constexpr std::uint32_t mood_period = 8;
inline constexpr std::uint32_t way_around_wall_cells = 60;
inline constexpr std::uint32_t horde_walker_limit = 20000;

struct UnitDefinition {
    std::string_view name;
    float range = 0.0F;
    float minimum_range = 0.0F;
    std::uint32_t cooldown_ticks = 0;
    std::int32_t damage = 0;
    float blast_radius = 0.0F;
    float projectile_speed = 0.0F;
    std::int32_t health = 0;
    bool needs_line_of_sight = false;
    sim::Color8 color;
};

inline constexpr std::array<UnitDefinition, unit_kind_count> unit_definitions = {{
    UnitDefinition{"Gunner", 36.0F, 0.0F, 6, 18, 0.0F, 0.0F, 260, true, sim::Color8{110, 222, 255, 255}},
    UnitDefinition{"Rocketeer", 76.0F, 14.0F, 90, 130, 8.0F, 46.0F, 200, false, sim::Color8{192, 172, 255, 255}},
}};

enum class Phase : std::uint32_t { build, defence, defeat, paused };

enum class CommandKind : std::uint8_t {
    none,
    place_wood_wall,
    remove_wall,
    place_gunner,
    place_rocketeer,
    move_unit,
    start_defence,
    new_game,
    call_horde,
    place_brick_wall,
    pause_defence,
    place_spawn,
    remove_spawn,
    count
};

enum class CommandResult : std::uint32_t {
    none,
    accepted,
    wrong_phase,
    no_budget,
    occupied,
    nothing_there,
    outside,
    at_limit,
    walkers_there,
    too_close
};

struct PlayerCommand {
    CommandKind kind = CommandKind::none;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t from_x = 0;
    std::uint32_t from_y = 0;
    std::uint32_t serial = 0;

    friend constexpr bool operator==(const PlayerCommand&, const PlayerCommand&) = default;
};

inline constexpr std::uint32_t command_serial_modulus = 4096;

std::uint64_t encode_command(const PlayerCommand& command) noexcept;
PlayerCommand decode_command(std::uint64_t bits) noexcept;
sim::ComponentEdit command_edit(std::uint64_t bits) noexcept;
std::uint64_t control_bits(const sim::SceneSimulation& simulation) noexcept;

struct ScriptedCommand {
    std::uint64_t tick = 0;
    PlayerCommand command;
};

struct BlockParameters {
    CityParameters city;
    std::uint32_t stress_walkers = 0;
    std::array<std::uint32_t, wall_kind_count> wall_budget = {32, 16};
    std::array<std::uint32_t, unit_kind_count> unit_budget = {8, 4};
    bool autoplay = true;
    std::uint32_t wall_detour_cells = 0;
    std::uint32_t patience_seconds = 20;
};

inline constexpr std::uint32_t stress_cells_per_walker = 1;

std::uint32_t stress_map_cells(std::uint32_t stress_walkers) noexcept;
std::uint32_t scaled_budget(std::uint32_t budget, std::uint32_t stress_walkers) noexcept;
BlockParameters parameters_from_config(const sim::SceneConfig& config);

struct Summary {
    Phase phase = Phase::build;
    std::uint64_t defence_ticks = 0;
    std::int32_t core_health = 0;
    std::uint32_t walkers = 0;
    std::array<std::uint32_t, walker_kind_count> walkers_by_kind{};
    std::uint32_t peak_walkers = 0;
    std::uint64_t spawned = 0;
    std::uint64_t breaches = 0;
    std::uint64_t kills = 0;
    std::uint32_t pressing = 0;
    std::uint32_t peak_pressing = 0;
    std::uint32_t going_around = 0;
    std::uint32_t spawn_points = 0;
    std::uint32_t structural_changes = 0;
    std::uint64_t structural_total = 0;
    std::uint32_t flow_rebuilds = 0;
    std::uint32_t gates = 0;
    std::uint32_t walls = 0;
    std::uint32_t units = 0;
    std::array<std::uint32_t, unit_kind_count> units_by_kind{};
    std::uint32_t rockets = 0;
    std::uint32_t wall_budget = 0;
    std::uint32_t unit_budget = 0;
    std::uint32_t walls_used = 0;
    std::uint32_t units_used = 0;
    std::array<std::uint32_t, wall_kind_count> wall_budget_by_kind{};
    std::array<std::uint32_t, wall_kind_count> walls_used_by_kind{};
    std::array<std::uint32_t, unit_kind_count> unit_budget_by_kind{};
    std::array<std::uint32_t, unit_kind_count> units_used_by_kind{};
    std::uint64_t shots = 0;
    std::uint64_t rockets_fired = 0;
    std::uint32_t commands_accepted = 0;
    std::uint32_t commands_rejected = 0;
    CommandResult last_result = CommandResult::none;
    bool autoplay = false;
};

struct UnitView {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t kind = 0;
    bool rooftop = false;
    std::uint32_t redeploy = 0;
    std::uint32_t from_x = 0;
    std::uint32_t from_y = 0;
    std::uint32_t cooldown = 0;
    std::int32_t health = 0;
};

struct WallView {
    CellRect cells;
    std::int32_t health = 0;
    std::uint32_t kind = 0;
};

struct OrderPreview {
    CommandResult result = CommandResult::none;
    CellRect cells;
};

constexpr ecs::Entity control_entity() noexcept { return ecs::Entity{0, 0}; }

Summary summarize(const sim::SceneSimulation& simulation);
std::vector<UnitView> units_of(const sim::SceneSimulation& simulation);
std::vector<WallView> walls_of(const sim::SceneSimulation& simulation);
std::vector<CellRect> spawn_points_of(const sim::SceneSimulation& simulation);
OrderPreview preview_order(const sim::SceneSimulation& simulation, const PlayerCommand& command);
std::span<const ScriptedCommand> scripted_plan_of(const sim::SceneSimulation& simulation) noexcept;
bool scripted_order_is_due(const sim::SceneSimulation& simulation, std::uint64_t tick) noexcept;
void scripted_input(const sim::SceneSimulation& simulation, std::uint64_t tick,
                    std::vector<sim::ComponentEdit>& edits);
const CityMap* city_of(const sim::SceneSimulation& simulation) noexcept;
std::vector<std::uint8_t> flow_cells_of(const sim::SceneSimulation& simulation);
std::vector<std::vector<std::uint32_t>> gate_roads_of(const sim::SceneSimulation& simulation);
sim::WorldExtent extent_of(const sim::SceneSimulation& simulation);

bool waits_for_input(const sim::SceneSimulation& simulation);
void describe(const sim::SceneSimulation& simulation, std::string& out);
void setup_scene(sim::SceneSimulation& simulation);
void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out);
void collect_view_draw_list(const sim::SceneSimulation& simulation, const sim::DrawView& view, sim::DrawList& out);

}
