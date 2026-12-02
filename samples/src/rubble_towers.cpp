#include "strata/samples/rubble_towers.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

#include "strata/core/assertion.h"
#include "strata/core/integer_mix.h"
#include "strata/core/math_functions.h"
#include "strata/core/pcg32.h"
#include "strata/ecs/query.h"
#include "strata/ecs/read_view.h"
#include "strata/ecs/system_params.h"
#include "strata/sim/physics_systems.h"
#include "strata/sim/workload_components.h"
#include "strata/sim/workload_random.h"
#include "tower_components.h"
#include "tower_kernels.h"
#include "tower_look.h"

namespace strata::samples::towers {
namespace {

namespace physics = sim::physics;
using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using physics::BodyStamp;
using sim::workloads::LogicalId;
using sim::workloads::Position;
using sim::workloads::Velocity;
using Commands = ecs::Commands;

constexpr std::uint32_t layout_system = 0xff05U;
constexpr float wall_half_thickness = 1.0F;
constexpr float ground_half_thickness = 1.0F;
constexpr float column_gap = 0.02F;
constexpr float layer_gap = 0.01F;
constexpr float tower_gap = 4.0F;
constexpr float left_margin = 14.0F;
constexpr float right_margin = 10.0F;
constexpr float headroom = 14.0F;
constexpr float launcher_x_position = 6.0F;
constexpr float launcher_height_above_ground = 3.0F;
constexpr std::uint32_t blocks_per_tower = 450;
constexpr std::uint32_t minimum_blocks = 16;
constexpr std::uint32_t minimum_columns = 4;
constexpr std::uint32_t column_choices = 6;
constexpr std::uint32_t half_size_choices = 4;
constexpr std::uint32_t weight_base = 60;
constexpr std::uint32_t weight_spread = 80;
constexpr float smallest_half = 0.5F;
constexpr float half_step = 0.1F;
constexpr std::uint32_t pointer_axis_maximum = 65535;
constexpr std::uint32_t serial_shift = 32;
constexpr std::uint64_t serial_mask = 0xffffULL;
constexpr std::uint64_t lob_flag = 1ULL << 48U;
constexpr float minimum_horizontal_distance = 0.5F;
constexpr float standing_fraction_numerator = 7.0F;
constexpr float standing_fraction_denominator = 10.0F;
constexpr float projectile_restitution = 0.3F;
constexpr float projectile_friction = 0.3F;
constexpr float block_restitution = 0.05F;
constexpr float block_friction = 0.15F;
constexpr float kill_margin = 12.0F;

struct TowerScratch final : sim::SceneScratch {
    explicit TowerScratch(const physics::Settings& settings) : workspace(settings) {}

    const physics::PhysicsFrame* physics_frame() const noexcept override { return &workspace.frame; }

    sim::PhysicsWorkspace workspace;
};

struct Draft {
    std::uint32_t blocks = 0;
    std::uint32_t columns = 0;
    std::uint32_t layers = 0;
    float half = 0.5F;
};

std::uint32_t ceil_divide(std::uint32_t value, std::uint32_t divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

std::vector<Draft> draft_towers(std::uint64_t seed, std::uint32_t block_count, std::uint32_t max_layers) {
    const std::uint32_t count = std::clamp((block_count + blocks_per_tower / 2) / blocks_per_tower, 2U, max_towers);
    std::vector<Draft> drafts(count);
    std::vector<std::uint32_t> weights(count);
    std::uint64_t total_weight = 0;
    for (std::uint32_t index = 0; index < count; ++index) {
        core::Pcg32 random = sim::workload_stream(seed, 1, layout_system, index);
        weights[index] = weight_base + random.bounded(weight_spread);
        drafts[index].columns = minimum_columns + random.bounded(column_choices);
        drafts[index].half = smallest_half + half_step * static_cast<float>(random.bounded(half_size_choices));
        total_weight += weights[index];
    }
    std::uint32_t assigned = 0;
    for (std::uint32_t index = 0; index < count; ++index) {
        drafts[index].blocks = static_cast<std::uint32_t>(static_cast<std::uint64_t>(block_count) * weights[index] / total_weight);
        assigned += drafts[index].blocks;
    }
    for (std::uint32_t index = 0; assigned < block_count; index = (index + 1) % count) {
        ++drafts[index].blocks;
        ++assigned;
    }
    for (Draft& draft : drafts) {
        draft.layers = ceil_divide(draft.blocks, draft.columns);
        if (draft.layers > max_layers) {
            draft.columns = ceil_divide(draft.blocks, max_layers);
            draft.layers = ceil_divide(draft.blocks, draft.columns);
        }
    }
    return drafts;
}

float step_x_of(float half) noexcept { return 2.0F * half + column_gap; }
float step_y_of(float half) noexcept { return 2.0F * half + layer_gap; }

void add_container(physics::PhysicsLayout& layout, std::uint32_t first_static_id) {
    const float width = layout.settings.world_width;
    const float height = layout.settings.world_height;
    const physics::Body ground = physics::make_static_box(width * 0.5F, ground_half_thickness, 0.0F, 0.6F);
    const physics::Body wall = physics::make_static_box(wall_half_thickness, height * 0.5F, 0.0F, 0.2F);
    layout.bodies.push_back(physics::BodySpec{LogicalId{first_static_id},
                                              Position{width * 0.5F, height - ground_half_thickness}, Velocity{}, ground,
                                              true});
    layout.bodies.push_back(physics::BodySpec{LogicalId{first_static_id + 1},
                                              Position{wall_half_thickness, height * 0.5F}, Velocity{}, wall, true});
    layout.bodies.push_back(physics::BodySpec{LogicalId{first_static_id + 2},
                                              Position{width - wall_half_thickness, height * 0.5F}, Velocity{}, wall,
                                              true});
}

void add_tower_blocks(physics::PhysicsLayout& layout, const TowerPlan& plan, const TowerInfo& info) {
    const float step_x = step_x_of(info.half);
    const float step_y = step_y_of(info.half);
    const physics::Body block = physics::make_dynamic_body(physics::ShapeKind::box, info.half, info.half, 1.0F,
                                                           block_restitution, block_friction);
    for (std::uint32_t index = 0; index < info.blocks; ++index) {
        const std::uint32_t column = index % info.columns;
        const std::uint32_t layer = index / info.columns;
        physics::BodySpec spec;
        spec.id = LogicalId{info.first_id + index};
        spec.position.x = info.first_x + (static_cast<float>(column) + 0.5F) * step_x;
        spec.position.y = plan.ground_top - info.half - layer_gap - static_cast<float>(layer) * step_y;
        spec.body = block;
        layout.bodies.push_back(spec);
    }
}

void register_control(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const ecs::ComponentId control_id = world.register_component<TowerControl>();
    STRATA_ASSERT_MSG(control_id == 0, "the tower control component must be the first registered component");
    simulation.reflect<TowerControl>("Control", {STRATA_FIELD(TowerControl, bits)});
}

void reflect_bodies(sim::SceneSimulation& simulation) {
    simulation.reflect<Position>("Position", {STRATA_FIELD(Position, x), STRATA_FIELD(Position, y)});
    simulation.reflect<Velocity>("Velocity", {STRATA_FIELD(Velocity, x), STRATA_FIELD(Velocity, y)});
    simulation.reflect<LogicalId>("LogicalId", {STRATA_FIELD(LogicalId, value)});
    simulation.reflect<physics::Body>("Body", {STRATA_FIELD(physics::Body, restitution),
                                               STRATA_FIELD(physics::Body, friction)});
}

struct SpawnRequest {
    float target_x = 0.0F;
    float target_y = 0.0F;
    bool lob = false;
    bool scripted = false;
};

void spawn_projectile(Commands& commands, const auto& view, std::uint32_t row, const TowerPlan& plan,
                      const physics::Settings& settings, TowerTally& tally, const SpawnRequest& request) {
    const Velocity2 launch = aim_velocity(plan.launcher_x, plan.launcher_y, request.target_x, request.target_y,
                                          plan.launch_speed, settings.gravity_y, request.lob);
    const physics::Body body =
        physics::make_dynamic_body(physics::ShapeKind::circle, projectile_radius, projectile_radius,
                                   projectile_density, projectile_restitution, projectile_friction);
    commands.at(view, row).create(Position{plan.launcher_x, plan.launcher_y}, Velocity{launch.x, launch.y}, body,
                                  LogicalId{tally.next_projectile_id}, physics::ContactCache{});
    ++tally.next_projectile_id;
    ++tally.launched;
    if (request.scripted) {
        ++tally.scripted_launched;
    }
}

void add_launch_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Read<TowerControl>>, Res<TowerPlan>, Res<physics::Settings>,
                                      Res<BodyStamp>, ResMut<TowerTally>, Commands>(
        simulation.world(), "tower_launch",
        [](SystemContext& context, auto& controls, auto& plan_param, auto& settings_param, auto&, auto& tally_param,
           Commands& commands) {
            const TowerPlan& plan = *plan_param;
            const physics::Settings& settings = *settings_param;
            TowerTally& tally = *tally_param;
            const std::uint64_t tick = context.tick();
            const std::uint64_t seed = context.world().seed();
            controls.for_each_chunk(context, [&](const auto& view) {
                if (view.size() == 0) {
                    return;
                }
                const std::uint64_t bits = view.template read<TowerControl>()[0].bits;
                const std::uint32_t serial = serial_of(bits);
                if (serial != tally.seen_serial) {
                    tally.seen_serial = serial;
                    if (tick >= tally.next_allowed_tick && tally.launched < projectile_cap) {
                        const sim::WorldExtent extent{settings.world_width, settings.world_height};
                        const LaunchCommand command = decode_launch(bits, extent);
                        spawn_projectile(commands, view, 0, plan, settings, tally,
                                         SpawnRequest{command.x, command.y, command.lob, false});
                        tally.next_allowed_tick = static_cast<std::uint32_t>(tick) + launch_cooldown_ticks;
                    }
                }
                if (scripted_shot_due(plan, tick, tally.scripted_launched) && tally.launched < projectile_cap) {
                    const ShotTarget target = scripted_target(plan, seed, tally.scripted_launched);
                    spawn_projectile(commands, view, 0, plan, settings, tally,
                                     SpawnRequest{target.x, target.y, target.lob, true});
                }
            });
        });
}

void add_bounds_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Read<Position>, Read<Velocity>>, Res<physics::Settings>, Commands>(
        simulation.world(), "tower_bounds",
        [](SystemContext& context, auto& bodies, auto& settings_param, Commands& commands) {
            const physics::Settings& settings = *settings_param;
            const float low_x = -kill_margin;
            const float high_x = settings.world_width + kill_margin;
            const float high_y = settings.world_height + kill_margin;
            bodies.for_each_chunk(context, [&](const auto& view) {
                const auto positions = view.template read<Position>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    if (positions[row].x < low_x || positions[row].x > high_x || positions[row].y > high_y) {
                        commands.at(view, row).destroy(view.entity(row));
                    }
                }
            });
        });
}

template <typename Visit>
void for_each_stored_chunk(const ecs::World& world, Visit&& visit) {
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            visit(archetype, chunk);
        }
    }
}

std::uint64_t float_bits(float value) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

sim::DrawItem plate(float center_x, float top, float bottom, float half_width, sim::Color8 color) noexcept {
    const float half_height = (bottom - top) * 0.5F;
    const sim::DrawItem item =
        sim::decoration(center_x, top + half_height, half_width, color, sim::ShapeKind::rectangle);
    return sim::with_heading(item, 1.0F, 0.0F, half_height / half_width);
}

sim::DrawItem upright(float center_x, float base_y, float height, float width, sim::Color8 color) noexcept {
    return sim::bar_item(center_x, base_y, 0.0F, -1.0F, height, width, color, sim::DrawLayer::ground);
}

void add_ground(const TowerPlan& plan, float center_x, float half_width, sim::DrawList& out) {
    const float bottom = plan.ground_top + look::earth_below;
    out.items.push_back(plate(center_x, plan.ground_top, bottom, half_width, look::ground));
}

void add_walls(const TowerPlan& plan, float world_width, sim::DrawList& out) {
    const float wall_width = 2.0F * wall_half_thickness;
    for (const float center : {wall_half_thickness, world_width - wall_half_thickness}) {
        out.items.push_back(upright(center, plan.ground_top, plan.ground_top, wall_width, look::side_wall));
    }
}

void add_plinth(const TowerPlan& plan, sim::DrawList& out) {
    const float height = plan.ground_top - plan.launcher_y + 0.4F;
    const float width = 2.0F * look::plinth_half_width;
    out.items.push_back(upright(plan.launcher_x, plan.ground_top, height, width, look::plinth));
}

std::uint64_t backdrop_revision(const physics::Settings& settings, std::uint64_t seed) noexcept {
    const std::uint64_t extent = core::combine64(float_bits(settings.world_width), float_bits(settings.world_height));
    return core::combine64(core::combine64(seed, extent), look::backdrop_revision_salt) | 1ULL;
}

void add_backdrop(const TowerPlan& plan, const physics::Settings& settings, std::uint64_t seed, sim::DrawList& out) {
    const float center_x = settings.world_width * 0.5F;
    const float half_width = center_x + look::side_margin;
    add_ground(plan, center_x, half_width, out);
    add_walls(plan, settings.world_width, out);
    add_plinth(plan, out);
    out.static_count = out.items.size();
    out.static_revision = backdrop_revision(settings, seed);
}

struct LastShot {
    bool fired = false;
    std::uint64_t tick = 0;
    Velocity2 velocity{1.0F, -1.0F};
};

Velocity2 launcher_aim(const TowerPlan& plan, const physics::Settings& settings, float x, float y, bool lob) noexcept {
    return aim_velocity(plan.launcher_x, plan.launcher_y, x, y, plan.launch_speed, settings.gravity_y, lob);
}

LastShot last_shot(const sim::SceneSimulation& simulation, const TowerPlan& plan, const physics::Settings& settings) {
    LastShot shot;
    const std::uint64_t seed = simulation.config().seed;
    const ShotTarget first = scripted_target(plan, seed, 0);
    shot.velocity = launcher_aim(plan, settings, first.x, first.y, false);
    const TowerTally* tally = simulation.world().resource<TowerTally>();
    if (tally == nullptr) {
        return shot;
    }
    if (tally->scripted_launched > 0) {
        const std::uint32_t index = tally->scripted_launched - 1;
        const ShotTarget target = scripted_target(plan, seed, index);
        shot.fired = true;
        shot.tick = scripted_first_tick + static_cast<std::uint64_t>(scripted_interval_ticks) * index;
        shot.velocity = launcher_aim(plan, settings, target.x, target.y, target.lob);
    }
    if (tally->launched > tally->scripted_launched && tally->next_allowed_tick >= launch_cooldown_ticks) {
        const std::uint64_t manual_tick = tally->next_allowed_tick - launch_cooldown_ticks;
        if (!shot.fired || manual_tick >= shot.tick) {
            const LaunchCommand command =
                decode_launch(control_bits(simulation), sim::WorldExtent{settings.world_width, settings.world_height});
            shot.fired = true;
            shot.tick = manual_tick;
            shot.velocity = launcher_aim(plan, settings, command.x, command.y, command.lob);
        }
    }
    return shot;
}

struct Direction {
    float x = 1.0F;
    float y = 0.0F;
};

Direction unit_of(float x, float y, Direction fallback) noexcept {
    const float length_squared = x * x + y * y;
    if (!(length_squared > 1.0e-8F)) {
        return fallback;
    }
    const float inverse = 1.0F / core::math::sqrt(length_squared);
    return Direction{x * inverse, y * inverse};
}

void add_launcher(const sim::SceneSimulation& simulation, const TowerPlan& plan, const physics::Settings& settings,
                  sim::DrawList& out) {
    const LastShot shot = last_shot(simulation, plan, settings);
    const Direction aim = unit_of(shot.velocity.x, shot.velocity.y, Direction{0.7071F, -0.7071F});
    sim::DrawItem barrel = sim::bar_item(plan.launcher_x, plan.launcher_y, aim.x, aim.y, look::barrel_length,
                                         look::barrel_thickness, look::barrel, sim::DrawLayer::body);
    barrel.entity = control_entity();
    out.items.push_back(barrel);
    out.items.push_back(sim::decoration(plan.launcher_x, plan.launcher_y, look::barrel_thickness * 0.85F,
                                        look::outline_of(look::barrel), sim::ShapeKind::circle, sim::DrawLayer::body));
}

sim::Color8 block_face(const TowerPlan& plan, std::uint32_t logical_id, const Position& position) noexcept {
    HomePosition home;
    if (!home_position_of(plan, logical_id, home)) {
        return look::displaced;
    }
    const float dx = position.x - home.x;
    const float dy = position.y - home.y;
    return dx * dx + dy * dy > displaced_distance * displaced_distance ? look::displaced : look::standing;
}

struct ProjectileDraw {
    Position position;
    float radius = projectile_radius;
    ecs::Entity entity;
};

void add_projectile(const ProjectileDraw& shot, sim::DrawList& out) {
    const std::array<sim::DrawItem, 2> items = {
        sim::decoration(shot.position.x, shot.position.y, shot.radius, look::outline_of(look::shot),
                        sim::ShapeKind::circle, sim::DrawLayer::body),
        sim::decoration(shot.position.x, shot.position.y, shot.radius * look::projectile_fill_fraction, look::shot,
                        sim::ShapeKind::circle, sim::DrawLayer::body),
    };
    for (sim::DrawItem item : items) {
        item.entity = shot.entity;
        out.items.push_back(item);
    }
}

float mortar_units(float half, float pixels_per_unit) noexcept {
    return std::min(std::max(look::mortar_pixels / pixels_per_unit, look::mortar_fraction * half),
                    look::mortar_ceiling * half);
}

void collect_towers(const sim::SceneSimulation& simulation, float pixels_per_unit, sim::DrawList& out) {
    const ecs::World& world = simulation.world();
    const TowerPlan* plan = world.resource<TowerPlan>();
    const physics::Settings* settings = world.resource<physics::Settings>();
    if (plan == nullptr || settings == nullptr) {
        return;
    }
    add_backdrop(*plan, *settings, simulation.config().seed, out);
    add_launcher(simulation, *plan, *settings, out);
    out.fixed_count = out.items.size();
    std::vector<ProjectileDraw> projectiles;
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto positions = ecs::read_column<Position>(world, archetype, chunk);
        const auto bodies = ecs::read_column<physics::Body>(world, archetype, chunk);
        const auto ids = ecs::read_column<LogicalId>(world, archetype, chunk);
        if (positions.empty() || bodies.size() != positions.size() || ids.size() != positions.size()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < positions.size(); ++row) {
            const physics::Body& body = bodies[row];
            if (!(body.inverse_mass > 0.0F)) {
                continue;
            }
            if (ids[row].value >= plan->first_projectile_id) {
                projectiles.push_back(ProjectileDraw{positions[row], body.half_x, entities[row]});
                continue;
            }
            const sim::Color8 face = block_face(*plan, ids[row].value, positions[row]);
            const float mortar = mortar_units(body.half_x, pixels_per_unit);
            out.items.push_back(sim::DrawItem{positions[row].x, positions[row].y, body.half_x + column_gap,
                                              look::outline_of(face), sim::ShapeKind::rectangle, entities[row]});
            out.items.push_back(sim::DrawItem{positions[row].x, positions[row].y, body.half_x - mortar, face,
                                              sim::ShapeKind::rectangle, entities[row]});
        }
    });
    for (const ProjectileDraw& shot : projectiles) {
        add_projectile(shot, out);
    }
}

}

TowerParameters parameters_from_values(const std::vector<double>& values) {
    const auto value_at = [&values](std::size_t index) {
        return index < values.size() ? values[index] : parameters[index].default_value;
    };
    TowerParameters result;
    result.scripted = value_at(0) != 0.0;
    result.launch_speed = static_cast<float>(value_at(1));
    result.gravity = static_cast<float>(value_at(2));
    result.max_layers = std::clamp(static_cast<std::uint32_t>(value_at(3)), 4U, max_layers_limit);
    return result;
}

TowerLayout make_tower_layout(std::uint64_t seed, std::uint32_t block_count, const TowerParameters& tower_parameters) {
    const std::uint32_t blocks = std::max(block_count, minimum_blocks);
    const std::vector<Draft> drafts = draft_towers(seed, blocks, tower_parameters.max_layers);
    TowerLayout result;
    TowerPlan& plan = result.plan;
    plan.tower_count = static_cast<std::uint32_t>(drafts.size());
    plan.block_count = blocks;
    plan.first_projectile_id = blocks + 3;
    plan.scripted = tower_parameters.scripted ? 1U : 0U;
    plan.scripted_shots = plan.tower_count * 2;
    plan.launch_speed = tower_parameters.launch_speed;
    plan.column_gap = column_gap;
    plan.layer_gap = layer_gap;
    float width = left_margin + right_margin;
    float tallest = 0.0F;
    std::uint32_t next_id = 0;
    float first_x = left_margin;
    for (std::uint32_t index = 0; index < plan.tower_count; ++index) {
        const Draft& draft = drafts[index];
        TowerInfo& info = plan.towers[index];
        info.half = draft.half;
        info.columns = draft.columns;
        info.blocks = draft.blocks;
        info.first_id = next_id;
        info.first_x = first_x;
        info.height = static_cast<float>(draft.layers) * step_y_of(draft.half);
        const float tower_width = static_cast<float>(draft.columns) * step_x_of(draft.half);
        first_x += tower_width + tower_gap;
        width += tower_width + tower_gap;
        tallest = std::max(tallest, info.height);
        next_id += draft.blocks;
    }
    const float height = 2.0F * ground_half_thickness + tallest + headroom;
    plan.ground_top = height - 2.0F * ground_half_thickness;
    plan.launcher_x = launcher_x_position;
    plan.launcher_y = plan.ground_top - launcher_height_above_ground;
    physics::Settings settings;
    settings.gravity_y = tower_parameters.gravity;
    settings.world_width = width;
    settings.world_height = height;
    settings.max_grid_half_extent = std::max(projectile_radius, smallest_half + half_step * static_cast<float>(half_size_choices - 1));
    result.physics.settings = settings;
    result.physics.bodies.reserve(static_cast<std::size_t>(blocks) + 3);
    for (std::uint32_t index = 0; index < plan.tower_count; ++index) {
        add_tower_blocks(result.physics, plan, plan.towers[index]);
    }
    add_container(result.physics, blocks);
    return result;
}

bool home_position_of(const TowerPlan& plan, std::uint32_t logical_id, HomePosition& out) noexcept {
    if (logical_id >= plan.block_count) {
        return false;
    }
    for (std::uint32_t tower = 0; tower < plan.tower_count; ++tower) {
        const TowerInfo& info = plan.towers[tower];
        if (logical_id >= info.first_id && logical_id < info.first_id + info.blocks) {
            const std::uint32_t index = logical_id - info.first_id;
            const std::uint32_t column = index % info.columns;
            const std::uint32_t layer = index / info.columns;
            out.x = info.first_x + (static_cast<float>(column) + 0.5F) * step_x_of(info.half);
            out.y = plan.ground_top - info.half - layer_gap - static_cast<float>(layer) * step_y_of(info.half);
            out.tower = tower;
            out.layer = layer;
            return true;
        }
    }
    return false;
}

std::uint64_t encode_launch(const LaunchCommand& command, const sim::WorldExtent& extent) noexcept {
    const float unit_x = std::clamp(command.x / extent.width, 0.0F, 1.0F);
    const float unit_y = std::clamp(command.y / extent.height, 0.0F, 1.0F);
    const auto quantised_x = static_cast<std::uint64_t>(unit_x * static_cast<float>(pointer_axis_maximum) + 0.5F);
    const auto quantised_y = static_cast<std::uint64_t>(unit_y * static_cast<float>(pointer_axis_maximum) + 0.5F);
    return quantised_x | (quantised_y << 16U) | ((static_cast<std::uint64_t>(command.serial) & serial_mask) << serial_shift) |
           (command.lob ? lob_flag : 0ULL);
}

LaunchCommand decode_launch(std::uint64_t bits, const sim::WorldExtent& extent) noexcept {
    LaunchCommand command;
    command.x = static_cast<float>(bits & 0xffffU) / static_cast<float>(pointer_axis_maximum) * extent.width;
    command.y = static_cast<float>((bits >> 16U) & 0xffffU) / static_cast<float>(pointer_axis_maximum) * extent.height;
    command.serial = serial_of(bits);
    command.lob = (bits & lob_flag) != 0U;
    return command;
}

std::uint32_t serial_of(std::uint64_t bits) noexcept {
    return static_cast<std::uint32_t>((bits >> serial_shift) & serial_mask);
}

sim::ComponentEdit launch_edit(std::uint64_t bits) noexcept {
    sim::ComponentEdit edit;
    edit.entity = control_entity();
    edit.component = 0;
    edit.offset = static_cast<std::uint32_t>(offsetof(TowerControl, bits));
    edit.type = ecs::FieldType::u64;
    edit.bits = bits;
    return edit;
}

std::uint64_t control_bits(const sim::SceneSimulation& simulation) noexcept {
    const ecs::World& world = simulation.world();
    if (!world.alive(control_entity()) || !world.has_id(control_entity(), 0)) {
        return 0;
    }
    TowerControl control;
    std::memcpy(&control, world.get_bytes(control_entity(), 0), sizeof(control));
    return control.bits;
}

sim::WorldExtent extent_of(const sim::SceneSimulation& simulation) {
    const physics::Settings* settings = simulation.world().resource<physics::Settings>();
    if (settings == nullptr) {
        return sim::WorldExtent{160.0F, 100.0F};
    }
    return sim::WorldExtent{settings->world_width, settings->world_height};
}

const TowerPlan* plan_of(const sim::SceneSimulation& simulation) noexcept {
    return simulation.world().resource<TowerPlan>();
}

Velocity2 aim_velocity(float from_x, float from_y, float to_x, float to_y, float speed, float gravity,
                       bool lob) noexcept {
    const float dx = to_x - from_x;
    const float rise = from_y - to_y;
    const float speed_squared = speed * speed;
    if (dx < minimum_horizontal_distance || gravity <= 0.0F) {
        const float length = core::math::sqrt(dx * dx + rise * rise);
        if (!(length > 0.0F)) {
            return Velocity2{speed, 0.0F};
        }
        return Velocity2{speed * dx / length, -speed * rise / length};
    }
    const float discriminant =
        speed_squared * speed_squared - gravity * (gravity * dx * dx + 2.0F * rise * speed_squared);
    const float root = discriminant > 0.0F ? core::math::sqrt(discriminant) : 0.0F;
    const float tangent = (speed_squared + (lob ? root : -root)) / (gravity * dx);
    const float norm = core::math::sqrt(1.0F + tangent * tangent);
    return Velocity2{speed / norm, -speed * tangent / norm};
}

Summary summarize(const sim::SceneSimulation& simulation) {
    Summary summary;
    const ecs::World& world = simulation.world();
    const TowerPlan* plan = world.resource<TowerPlan>();
    if (plan == nullptr) {
        return summary;
    }
    std::array<std::uint32_t, max_towers> intact{};
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto positions = ecs::read_column<Position>(world, archetype, chunk);
        const auto velocities = ecs::read_column<Velocity>(world, archetype, chunk);
        const auto ids = ecs::read_column<LogicalId>(world, archetype, chunk);
        if (positions.empty() || velocities.size() != positions.size() || ids.size() != positions.size()) {
            return;
        }
        for (std::size_t row = 0; row < positions.size(); ++row) {
            ++summary.bodies;
            const float speed_squared = velocities[row].x * velocities[row].x + velocities[row].y * velocities[row].y;
            HomePosition home;
            if (!home_position_of(*plan, ids[row].value, home)) {
                ++summary.projectiles_alive;
                continue;
            }
            ++summary.blocks;
            const float speed = core::math::sqrt(speed_squared);
            summary.max_block_speed = std::max(summary.max_block_speed, speed);
            if (speed_squared > in_motion_speed * in_motion_speed) {
                ++summary.blocks_in_motion;
            }
            const float dx = positions[row].x - home.x;
            const float dy = positions[row].y - home.y;
            summary.max_block_displacement =
                std::max(summary.max_block_displacement, core::math::sqrt(dx * dx + dy * dy));
            if (dx * dx + dy * dy > displaced_distance * displaced_distance) {
                ++summary.blocks_displaced;
            } else {
                ++intact[home.tower];
            }
        }
    });
    summary.towers = plan->tower_count;
    if (summary.blocks < plan->block_count) {
        const std::uint32_t removed = plan->block_count - summary.blocks;
        summary.blocks += removed;
        summary.blocks_displaced += removed;
    }
    for (std::uint32_t tower = 0; tower < plan->tower_count; ++tower) {
        const float needed = static_cast<float>(plan->towers[tower].blocks) * standing_fraction_numerator /
                             standing_fraction_denominator;
        summary.towers_standing += static_cast<float>(intact[tower]) >= needed ? 1U : 0U;
    }
    if (const TowerTally* tally = world.resource<TowerTally>(); tally != nullptr) {
        summary.launched = tally->launched;
        summary.scripted_launched = tally->scripted_launched;
    }
    return summary;
}

void setup_scene(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const TowerParameters tower_parameters = parameters_from_values(simulation.config().parameters);
    const std::uint32_t requested = simulation.config().entity_count;
    TowerLayout layout = make_tower_layout(simulation.config().seed, requested, tower_parameters);
    register_control(simulation);
    const ecs::Entity control = world.create_with(TowerControl{});
    STRATA_ASSERT_MSG(control == control_entity(), "the tower control entity must receive the documented handle");
    sim::register_physics_types(world, layout.physics.settings);
    reflect_bodies(simulation);
    world.insert_resource(layout.plan);
    TowerTally tally;
    tally.next_projectile_id = layout.plan.first_projectile_id;
    world.insert_resource(tally);
    sim::create_physics_bodies(world, layout.physics);
    TowerScratch& scratch = simulation.emplace_scratch<TowerScratch>(layout.physics.settings);
    add_launch_system(simulation);
    sim::add_physics_systems(world, simulation.scheduler(), scratch.workspace);
    add_bounds_system(simulation);
}

void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out) {
    collect_towers(simulation, look::framing_pixels_per_unit, out);
}

void collect_view_draw_list(const sim::SceneSimulation& simulation, const sim::DrawView& view, sim::DrawList& out) {
    collect_towers(simulation, std::max(view.pixels_per_unit, 1.0e-3F), out);
}

}
