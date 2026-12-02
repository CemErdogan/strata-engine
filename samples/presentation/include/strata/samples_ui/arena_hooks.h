#pragma once

#include "strata/studio/scene_hooks.h"

namespace strata::samples_ui {

const studio::SceneHooks& arena_hooks() noexcept;

void draw_arena_hud(const studio::HudContext& context);

}
