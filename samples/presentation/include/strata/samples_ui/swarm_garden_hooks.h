#pragma once

#include "strata/studio/scene_hooks.h"

namespace strata::samples_ui {

const studio::SceneHooks& swarm_garden_hooks() noexcept;

void map_garden_input(const studio::ViewportInput& input, const sim::SceneState& state,
                      std::vector<sim::ComponentEdit>& edits);
void draw_garden_hud(const studio::HudContext& context);

}
