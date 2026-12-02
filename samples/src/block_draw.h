#pragma once

#include "strata/sim/draw_list.h"
#include "strata/sim/scene_simulation.h"

namespace strata::samples::block {

void draw_block_scene(const sim::SceneSimulation& simulation, const sim::DrawView* view, sim::DrawList& out);

}
