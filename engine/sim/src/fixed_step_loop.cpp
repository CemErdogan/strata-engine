#include "strata/sim/fixed_step_loop.h"

#include <utility>

#include "strata/core/assertion.h"

namespace strata::sim {

InputFrame step_scene_tick(const SceneDefinition& scene, SceneState& state) {
    STRATA_ASSERT_MSG(pool_matches_threads(state), "the scene thread count must match the pool it runs on");
    ensure_simulation(scene, state);
    if (scene.scripted_input != nullptr && state.pending_input.edits.empty()) {
        scene.scripted_input(*state.simulation, state.tick, state.pending_input.edits);
    }
    InputFrame input = std::move(state.pending_input);
    state.pending_input = InputFrame{};
    input.tick = state.tick;
    state.simulation->step(input, state.pool);
    ++state.tick;
    return input;
}

void run_fixed_steps(const SceneDefinition& scene, SceneState& state, std::uint64_t tick_count) {
    STRATA_ASSERT_MSG(pool_matches_threads(state), "the scene thread count must match the pool it runs on");
    ensure_simulation(scene, state);
    for (std::uint64_t step = 0; step < tick_count; ++step) {
        static_cast<void>(step_scene_tick(scene, state));
    }
}

bool restore_scene_to_tick(SceneState& state, std::uint64_t tick) {
    if (!state.simulation || !state.simulation->restore_snapshot(tick)) {
        return false;
    }
    state.tick = tick;
    return true;
}

void resimulate_scene_to_tick(const SceneDefinition& scene, SceneState& state, std::uint64_t target_tick,
                              std::span<const InputFrame> replacement_inputs) {
    STRATA_ASSERT_MSG(pool_matches_threads(state), "the scene thread count must match the pool it runs on");
    ensure_simulation(scene, state);
    STRATA_ASSERT_MSG(target_tick >= state.tick, "resimulation only moves forward");
    while (state.tick < target_tick) {
        const InputFrame* input = nullptr;
        for (const InputFrame& replacement : replacement_inputs) {
            if (replacement.tick == state.tick) {
                input = &replacement;
                break;
            }
        }
        if (input == nullptr) {
            input = state.simulation->applied_input(state.tick);
        }
        InputFrame frame;
        frame.tick = state.tick;
        if (input != nullptr) {
            frame.edits = input->edits;
        }
        state.simulation->step(frame, state.pool);
        ++state.tick;
    }
}

}
