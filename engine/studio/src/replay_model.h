#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "strata/ecs/snapshot_ring.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/recording.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_run.h"

namespace strata::studio {

inline constexpr std::uint32_t default_history_capacity = 64;
inline constexpr std::array<std::uint32_t, 5> history_capacity_options = {16, 32, 64, 120, 240};

struct HistorySettings {
    bool enabled = false;
    std::uint32_t capacity = default_history_capacity;
    ecs::SnapshotMode mode = ecs::SnapshotMode::dirty;
    bool chosen_by_user = false;
    bool from_scene = false;
    bool held_off = false;
};

struct ReplayState {
    std::uint64_t high_water = 0;
    std::vector<sim::InputFrame> input_log;
    bool recording = false;
    sim::Recording recording_data;
    bool playback = false;
    sim::Recording playback_data;
    std::optional<sim::Divergence> playback_divergence;
    std::string file_path = "strata_recording.rec";
    std::string status;
};

struct ReplayView {
    bool history_enabled = false;
    bool has_simulation = false;
    std::uint64_t tick = 0;
    std::uint32_t capacity = 0;
    std::uint32_t occupancy = 0;
    std::optional<std::uint64_t> ring_oldest;
    std::optional<std::uint64_t> ring_newest;
    std::uint64_t high_water = 0;
    std::uint64_t timeline_begin = 0;
    std::uint64_t timeline_end = 0;
    bool can_step_back = false;
    bool can_step_forward = false;
};

ReplayView build_replay_view(const sim::SceneState& state, const ReplayState& replay, const HistorySettings& history);
const sim::InputFrame* logged_input(const ReplayState& replay, std::uint64_t tick) noexcept;
void truncate_input_log(ReplayState& replay, std::uint64_t first_dropped_tick);
bool is_resimulable(const ReplayView& view, std::uint64_t tick) noexcept;

}
