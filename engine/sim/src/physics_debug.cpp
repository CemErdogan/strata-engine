#include "strata/sim/physics_debug.h"

#include <cstddef>

#include "strata/ecs/read_view.h"
#include "strata/sim/workload_components.h"

namespace strata::sim {

const physics::PhysicsFrame* scene_physics_frame(const SceneSimulation& simulation) noexcept {
    const SceneScratch* scratch = simulation.scratch();
    return scratch == nullptr ? nullptr : scratch->physics_frame();
}

void collect_body_bounds(const ecs::World& world, std::vector<BodyBoundsView>& out) {
    out.clear();
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto positions = ecs::read_column<workloads::Position>(world, archetype, chunk);
            const auto bodies = ecs::read_column<physics::Body>(world, archetype, chunk);
            const auto ids = ecs::read_column<workloads::LogicalId>(world, archetype, chunk);
            if (positions.empty() || bodies.empty() || ids.empty()) {
                continue;
            }
            const auto entities = archetype.entities(chunk);
            for (std::size_t row = 0; row < positions.size(); ++row) {
                const physics::Body& body = bodies[row];
                out.push_back(BodyBoundsView{entities[row], ids[row].value, body.shape, !(body.inverse_mass > 0.0F),
                                             core::Vec2{positions[row].x, positions[row].y},
                                             core::Vec2{body.half_x, body.half_y}});
            }
        }
    }
}

void collect_body_velocities(const ecs::World& world, std::vector<BodyVelocityView>& out) {
    out.clear();
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto positions = ecs::read_column<workloads::Position>(world, archetype, chunk);
            const auto velocities = ecs::read_column<workloads::Velocity>(world, archetype, chunk);
            const auto bodies = ecs::read_column<physics::Body>(world, archetype, chunk);
            if (positions.empty() || velocities.empty() || bodies.empty()) {
                continue;
            }
            const auto entities = archetype.entities(chunk);
            for (std::size_t row = 0; row < positions.size(); ++row) {
                out.push_back(BodyVelocityView{entities[row], core::Vec2{positions[row].x, positions[row].y},
                                               core::Vec2{velocities[row].x, velocities[row].y}});
            }
        }
    }
}

void collect_occupied_grid_cells(const physics::PhysicsFrame& frame, std::vector<GridCellView>& out) {
    out.clear();
    const SpatialGrid& grid = frame.grid();
    const SpatialGridConfig& config = grid.config();
    if (grid.item_count() == 0) {
        return;
    }
    for (std::uint32_t cell = 0; cell < grid.cell_count(); ++cell) {
        const std::uint32_t count = static_cast<std::uint32_t>(grid.cell_items(cell).size());
        if (count == 0) {
            continue;
        }
        const float column = static_cast<float>(cell % config.columns);
        const float row = static_cast<float>(cell / config.columns);
        const core::Vec2 min{config.origin.x + column * config.cell_size, config.origin.y + row * config.cell_size};
        out.push_back(GridCellView{cell, min, core::Vec2{min.x + config.cell_size, min.y + config.cell_size}, count});
    }
}

void collect_contacts(const physics::PhysicsFrame& frame, std::vector<ContactView>& out) {
    out.clear();
    out.reserve(frame.contacts().size());
    for (const physics::Contact& contact : frame.contacts()) {
        out.push_back(ContactView{contact.logical_a, contact.logical_b, contact.point, contact.normal,
                                  contact.penetration, contact.normal_impulse, contact.tangent_impulse});
    }
}

}
