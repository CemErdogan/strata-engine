#include "strata/sim/swarm_scene.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <vector>

#include "strata/ecs/read_view.h"
#include "strata/sim/flock_kernels.h"
#include "strata/sim/flocking_systems.h"
#include "strata/sim/workload_components.h"

namespace strata::sim {
namespace {

using workloads::LogicalId;
using workloads::Position;
using workloads::Velocity;
namespace flock = workloads::flock;

constexpr float boid_draw_radius = 2.5F;

struct SwarmScratch final : SceneScratch {
    explicit SwarmScratch(const flock::Settings& settings) : frame(settings) {}

    FlockingFrame frame;
};

std::uint8_t channel_from_unit(float unit, float low, float span) {
    const float clamped = std::clamp(unit, -1.0F, 1.0F);
    return static_cast<std::uint8_t>(low + span * (clamped + 1.0F) * 0.5F);
}

Color8 heading_color(const Velocity& velocity, float max_speed) {
    const float inverse = 1.0F / max_speed;
    const float x = velocity.x * inverse;
    const float y = velocity.y * inverse;
    return Color8{channel_from_unit(x, 70.0F, 185.0F), channel_from_unit(y, 90.0F, 165.0F),
                  channel_from_unit(-x, 150.0F, 105.0F), 255};
}

flock::Settings settings_from(const SceneConfig& config) {
    flock::Settings settings = flock::make_settings(config.entity_count);
    const std::vector<double>& values = config.parameters;
    float* const fields[] = {&settings.cohesion, &settings.alignment, &settings.separation,
                             &settings.separation_radius, &settings.wander};
    for (std::size_t index = 0; index < std::size(fields); ++index) {
        const double value = index < values.size() ? values[index] : swarm_parameters[index].default_value;
        *fields[index] = static_cast<float>(value);
    }
    return settings;
}

void reflect_swarm_components(SceneSimulation& simulation) {
    simulation.reflect<Position>("Position", {STRATA_FIELD(Position, x), STRATA_FIELD(Position, y)});
    simulation.reflect<Velocity>("Velocity", {STRATA_FIELD(Velocity, x), STRATA_FIELD(Velocity, y)});
    simulation.reflect<LogicalId>("LogicalId", {STRATA_FIELD(LogicalId, value)});
}

}

void setup_swarm_scene(SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const flock::Settings settings = settings_from(simulation.config());
    register_flocking_types(world, settings);
    reflect_swarm_components(simulation);
    create_flock(world, simulation.config().seed, simulation.config().entity_count, settings);
    SwarmScratch& scratch = simulation.emplace_scratch<SwarmScratch>(settings);
    add_flocking_systems(world, simulation.scheduler(), scratch.frame);
}

WorldExtent swarm_extent(const SceneSimulation& simulation) {
    const flock::Settings* settings = simulation.world().resource<flock::Settings>();
    if (settings == nullptr) {
        return swarm_default_extent;
    }
    return WorldExtent{settings->width, settings->height};
}

void collect_swarm_draw_list(const SceneSimulation& simulation, DrawList& out) {
    const ecs::World& world = simulation.world();
    const flock::Settings* settings = world.resource<flock::Settings>();
    const float max_speed = settings != nullptr ? settings->max_speed : flock::Settings{}.max_speed;
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto positions = ecs::read_column<Position>(world, archetype, chunk);
            const auto velocities = ecs::read_column<Velocity>(world, archetype, chunk);
            if (positions.empty() || velocities.empty()) {
                continue;
            }
            const auto entities = archetype.entities(chunk);
            for (std::size_t row = 0; row < positions.size(); ++row) {
                out.items.push_back(DrawItem{positions[row].x, positions[row].y, boid_draw_radius,
                                             heading_color(velocities[row], max_speed), ShapeKind::circle,
                                             entities[row]});
            }
        }
    }
}

}
