#include "strata/sim/rubble_scene.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "strata/ecs/read_view.h"
#include "strata/sim/palette.h"
#include "strata/sim/physics_layouts.h"
#include "strata/sim/physics_systems.h"
#include "strata/sim/workload_components.h"

namespace strata::sim {
namespace {

using workloads::LogicalId;
using workloads::Position;
using workloads::Velocity;

constexpr Color8 static_color = palette::structure_dark;
constexpr Color8 box_color = palette::structure_light;
constexpr Color8 circle_color = palette::accent_one;
constexpr Color8 projectile_color = palette::alert;
constexpr float projectile_threshold = 0.85F;

struct RubbleScratch final : SceneScratch {
    explicit RubbleScratch(const physics::Settings& settings) : workspace(settings) {}

    const physics::PhysicsFrame* physics_frame() const noexcept override { return &workspace.frame; }

    PhysicsWorkspace workspace;
};

physics::RubbleParameters parameters_from(const SceneConfig& config) {
    physics::RubbleParameters parameters;
    float* const fields[] = {&parameters.gravity, &parameters.projectile_speed};
    for (std::size_t index = 0; index < std::size(fields); ++index) {
        const double value =
            index < config.parameters.size() ? config.parameters[index] : rubble_parameters[index].default_value;
        *fields[index] = static_cast<float>(value);
    }
    return parameters;
}

void reflect_rubble_components(SceneSimulation& simulation) {
    simulation.reflect<Position>("Position", {STRATA_FIELD(Position, x), STRATA_FIELD(Position, y)});
    simulation.reflect<Velocity>("Velocity", {STRATA_FIELD(Velocity, x), STRATA_FIELD(Velocity, y)});
    simulation.reflect<LogicalId>("LogicalId", {STRATA_FIELD(LogicalId, value)});
    simulation.reflect<physics::Body>("Body", {STRATA_FIELD(physics::Body, restitution),
                                               STRATA_FIELD(physics::Body, friction)});
}

Color8 dynamic_color(const physics::Body& body) {
    if (body.shape == physics::ShapeKind::circle) {
        return body.half_x > projectile_threshold ? projectile_color : circle_color;
    }
    return box_color;
}

void append_tiled_box(const Position& position, const physics::Body& body, ecs::Entity entity, DrawList& out) {
    const bool horizontal = body.half_x >= body.half_y;
    const float tile_half = std::min(body.half_x, body.half_y);
    const float length = horizontal ? body.half_x : body.half_y;
    const auto tiles = static_cast<std::uint32_t>(length / tile_half + 0.5F);
    const float step = 2.0F * length / static_cast<float>(std::max(tiles, 1U));
    for (std::uint32_t tile = 0; tile < std::max(tiles, 1U); ++tile) {
        const float offset = -length + (static_cast<float>(tile) + 0.5F) * step;
        const float x = horizontal ? position.x + offset : position.x;
        const float y = horizontal ? position.y : position.y + offset;
        out.items.push_back(DrawItem{x, y, step * 0.5F, static_color, ShapeKind::rectangle, entity});
    }
}

}

void setup_rubble_scene(SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const physics::PhysicsLayout layout = physics::make_rubble_layout(
        simulation.config().seed, simulation.config().entity_count, parameters_from(simulation.config()));
    register_physics_types(world, layout.settings);
    reflect_rubble_components(simulation);
    create_physics_bodies(world, layout);
    RubbleScratch& scratch = simulation.emplace_scratch<RubbleScratch>(layout.settings);
    add_physics_systems(world, simulation.scheduler(), scratch.workspace);
}

WorldExtent rubble_extent(const SceneSimulation& simulation) {
    const physics::Settings* settings = simulation.world().resource<physics::Settings>();
    if (settings == nullptr) {
        return rubble_default_extent;
    }
    return WorldExtent{settings->world_width, settings->world_height};
}

void collect_rubble_draw_list(const SceneSimulation& simulation, DrawList& out) {
    const ecs::World& world = simulation.world();
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto positions = ecs::read_column<Position>(world, archetype, chunk);
            const auto bodies = ecs::read_column<physics::Body>(world, archetype, chunk);
            const auto ids = ecs::read_column<LogicalId>(world, archetype, chunk);
            if (positions.empty() || bodies.empty() || ids.empty()) {
                continue;
            }
            const auto entities = archetype.entities(chunk);
            for (std::size_t row = 0; row < positions.size(); ++row) {
                const physics::Body& body = bodies[row];
                if (!(body.inverse_mass > 0.0F) && body.shape == physics::ShapeKind::box && body.half_x != body.half_y) {
                    append_tiled_box(positions[row], body, entities[row], out);
                    continue;
                }
                const Color8 color = body.inverse_mass > 0.0F ? dynamic_color(body) : static_color;
                const ShapeKind shape =
                    body.shape == physics::ShapeKind::circle ? ShapeKind::circle : ShapeKind::rectangle;
                out.items.push_back(DrawItem{positions[row].x, positions[row].y, body.half_x, color, shape, entities[row]});
            }
        }
    }
}

}
