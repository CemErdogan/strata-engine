#pragma once

#include <array>
#include <cstdint>

#include "strata/sim/draw_list.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::sim {

inline constexpr std::uint32_t rubble_default_entity_count = 3000;
inline constexpr WorldExtent rubble_default_extent{160.0F, 100.0F};

inline constexpr std::array<SceneParameter, 2> rubble_parameters = {{
    SceneParameter{"gravity", ParameterKind::real, 20.0, 0.0, 80.0},
    SceneParameter{"projectile_speed", ParameterKind::real, 45.0, 0.0, 150.0},
}};

void setup_rubble_scene(SceneSimulation& simulation);
void collect_rubble_draw_list(const SceneSimulation& simulation, DrawList& out);
WorldExtent rubble_extent(const SceneSimulation& simulation);

}
