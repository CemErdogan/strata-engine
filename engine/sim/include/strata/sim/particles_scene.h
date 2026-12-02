#pragma once

#include <array>
#include <cstdint>

#include "strata/sim/draw_list.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::sim {

inline constexpr std::uint32_t particles_default_entity_count = 10000;

inline constexpr std::array<SceneParameter, 3> particles_parameters = {{
    SceneParameter{"gravity", ParameterKind::real, 520.0, 0.0, 1500.0},
    SceneParameter{"restitution", ParameterKind::real, 0.55, 0.0, 0.95},
    SceneParameter{"wake_chance_per_mille", ParameterKind::integer, 8.0, 0.0, 100.0},
}};

void setup_particles_scene(SceneSimulation& simulation);
void collect_particles_draw_list(const SceneSimulation& simulation, DrawList& out);

}
