#pragma once

#include "strata/studio/scene_hooks.h"

namespace strata::samples_ui {

const studio::SceneHooks& rubble_towers_hooks() noexcept;

void map_towers_input(const studio::ViewportInput& input, const sim::SceneState& state,
                      std::vector<sim::ComponentEdit>& edits);
void draw_towers_hud(const studio::HudContext& context);

}
