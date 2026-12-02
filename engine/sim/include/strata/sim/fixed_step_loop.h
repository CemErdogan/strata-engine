#pragma once

#include <cstdint>
#include <span>

#include "strata/sim/scene.h"

namespace strata::sim {

inline constexpr std::uint32_t ticks_per_second = 60;

InputFrame step_scene_tick(const SceneDefinition& scene, SceneState& state);
void run_fixed_steps(const SceneDefinition& scene, SceneState& state, std::uint64_t tick_count);

bool restore_scene_to_tick(SceneState& state, std::uint64_t tick);
void resimulate_scene_to_tick(const SceneDefinition& scene, SceneState& state, std::uint64_t target_tick,
                              std::span<const InputFrame> replacement_inputs = {});

}
