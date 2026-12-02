#pragma once

#include <array>
#include <cstdint>

#include "strata/sim/draw_list.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::sim {

inline constexpr std::uint32_t swarm_default_entity_count = 10000;
inline constexpr WorldExtent swarm_default_extent{1000.0F, 1000.0F};

inline constexpr std::array<SceneParameter, 5> swarm_parameters = {{
    SceneParameter{"cohesion", ParameterKind::real, 0.08, 0.0, 2.0},
    SceneParameter{"alignment", ParameterKind::real, 0.6, 0.0, 2.0},
    SceneParameter{"separation", ParameterKind::real, 20.0, 0.0, 100.0},
    SceneParameter{"separation_radius", ParameterKind::real, 10.0, 1.0, 20.0},
    SceneParameter{"wander", ParameterKind::real, 40.0, 0.0, 200.0},
}};

void setup_swarm_scene(SceneSimulation& simulation);
void collect_swarm_draw_list(const SceneSimulation& simulation, DrawList& out);
WorldExtent swarm_extent(const SceneSimulation& simulation);

}
