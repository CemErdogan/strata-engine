#include "replay_model.h"

#include <algorithm>

namespace strata::studio {

ReplayView build_replay_view(const sim::SceneState& state, const ReplayState& replay, const HistorySettings& history) {
    ReplayView view;
    view.history_enabled = history.enabled;
    view.has_simulation = state.simulation != nullptr;
    view.tick = state.tick;
    view.high_water = std::max(replay.high_water, state.tick);
    const ecs::SnapshotRing* ring = state.simulation ? state.simulation->snapshot_ring() : nullptr;
    if (ring != nullptr) {
        view.capacity = ring->capacity();
        view.occupancy = ring->occupancy();
        view.ring_oldest = ring->oldest_tick();
        view.ring_newest = ring->newest_tick();
    }
    view.timeline_begin = view.ring_oldest.value_or(view.tick);
    view.timeline_end = std::max(view.high_water, view.tick);
    view.can_step_back = ring != nullptr && view.tick > 0 && ring->holds(view.tick - 1);
    view.can_step_forward = view.tick < view.high_water;
    return view;
}

const sim::InputFrame* logged_input(const ReplayState& replay, std::uint64_t tick) noexcept {
    const auto found = std::lower_bound(replay.input_log.begin(), replay.input_log.end(), tick,
                                        [](const sim::InputFrame& frame, std::uint64_t value) { return frame.tick < value; });
    if (found == replay.input_log.end() || found->tick != tick) {
        return nullptr;
    }
    return &*found;
}

void truncate_input_log(ReplayState& replay, std::uint64_t first_dropped_tick) {
    const auto first = std::lower_bound(replay.input_log.begin(), replay.input_log.end(), first_dropped_tick,
                                        [](const sim::InputFrame& frame, std::uint64_t value) { return frame.tick < value; });
    replay.input_log.erase(first, replay.input_log.end());
}

bool is_resimulable(const ReplayView& view, std::uint64_t tick) noexcept {
    return tick > view.tick && tick <= view.high_water;
}

}
