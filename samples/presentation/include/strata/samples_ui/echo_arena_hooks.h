#pragma once

#include <cstdint>

#include "strata/studio/scene_hooks.h"

namespace strata::samples_ui {

const studio::SceneHooks& echo_arena_hooks() noexcept;

std::uint64_t first_player_command(const studio::ViewportInput& input, std::uint64_t previous);
std::uint64_t second_player_command(const studio::ViewportInput& input, std::uint64_t previous);
void draw_echo_hud(const studio::HudContext& context);

}
