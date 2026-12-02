#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <string>

#include "strata/core/log_buffer.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/tick_timing.h"
#include "strata/jobs/thread_pool.h"
#include "catch_up.h"
#include "monitor_model.h"
#include "network_model.h"
#include "replay_model.h"
#include "strata/core/sample_window.h"
#include "strata/core/stopwatch.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_catalog.h"
#include "strata/sim/workload.h"
#include "strata/studio/scene_hooks.h"

namespace strata::studio {

inline constexpr std::size_t timing_window_capacity = 600;
inline constexpr std::array<float, 6> time_scale_options = {0.25F, 0.5F, 1.0F, 2.0F, 4.0F, 8.0F};
inline constexpr std::size_t default_time_scale_index = 2;
inline constexpr std::size_t timing_history_capacity = 32;

struct EditorModel;

class TickObserver {
public:
    virtual ~TickObserver() = default;
    virtual void before_final_tick_of_frame(EditorModel& model) = 0;
};

struct StateHashCache {
    const sim::SceneSimulation* simulation = nullptr;
    std::uint64_t tick = 0;
    std::uint64_t epoch = 0;
    std::uint64_t value = 0;
    bool valid = false;
};

struct EditorModel {
    EditorModel(core::LogBuffer& log_buffer, const sim::SceneCatalog& scene_catalog);

    core::LogBuffer* log;
    const sim::SceneCatalog* catalog;
    std::span<const SceneHooks> hooks{};
    sim::WorkloadFactory workload_factory = nullptr;
    std::vector<std::uint32_t> thread_choices;
    std::size_t scene_index = 0;
    std::uint64_t seed = 0;
    std::uint64_t seed_field = 0;
    std::uint32_t threads = 1;
    std::uint32_t requested_entities = 0;
    std::vector<double> scene_parameters;
    ecs::Entity selected = ecs::null_entity;
    bool playing = true;
    std::size_t time_scale_index = default_time_scale_index;
    std::unique_ptr<jobs::ThreadPool> pool;
    sim::SceneState state;
    double accumulator_seconds = 0.0;
    CatchUpGovernor catch_up;
    TickClock tick_clock;
    core::Stopwatch wall_clock;
    std::uint64_t world_epoch = 0;
    bool measure_ticks = true;
    bool synthetic_timing = false;
    bool quit_requested = false;
    bool timing_wanted = false;
    std::vector<ecs::TickTiming> timing_history;
    HistorySettings history;
    ReplayState replay;
    DeterminismMonitor monitor;
    NetworkModel network;
    core::SampleWindow frame_ms{timing_window_capacity};
    core::SampleWindow tick_ms{timing_window_capacity};
    std::uint32_t hud_flags = 0;
    bool history_scrubbing = false;
    mutable StateHashCache hash_cache;
};

const sim::SceneDefinition& current_scene(const EditorModel& model);
void select_scene(EditorModel& model, std::size_t index);
void start_scene(EditorModel& model, std::size_t index, std::uint64_t seed, std::uint32_t entities,
                 std::vector<double> parameters);
bool selection_alive(const EditorModel& model) noexcept;
ecs::Entity lowest_live_entity(const EditorModel& model) noexcept;
std::string component_label(const EditorModel& model, ecs::ComponentId id);
void restart_scene(EditorModel& model);
void apply_seed(EditorModel& model, std::uint64_t seed);
void set_threads(EditorModel& model, std::uint32_t threads);
void cycle_threads(EditorModel& model);
void step_tick(EditorModel& model);
void apply_timing_capture(EditorModel& model);
void advance_real_time(EditorModel& model, double seconds, TickObserver* observer = nullptr);
float interpolation_alpha(const EditorModel& model);
double tick_clock_ms(EditorModel& model);
float current_time_scale(const EditorModel& model);

void prepare_tick_input(EditorModel& model);
void note_completed_tick(EditorModel& model, const sim::InputFrame& applied, std::uint64_t tick_before, bool from_log);
void set_history_enabled(EditorModel& model, bool enabled);
void set_history_capacity(EditorModel& model, std::uint32_t capacity);
void set_history_mode(EditorModel& model, ecs::SnapshotMode mode);
bool rewind_to_tick(EditorModel& model, std::uint64_t tick);
bool jump_to_tick(EditorModel& model, std::uint64_t tick);
bool scrub_to_tick(EditorModel& model, std::uint64_t tick);
bool step_back(EditorModel& model);
void start_recording(EditorModel& model);
void stop_recording(EditorModel& model);
bool save_current_recording(EditorModel& model);
bool load_recording_file(EditorModel& model);
void stop_playback(EditorModel& model);
std::uint32_t default_shadow_threads(const EditorModel& model);
void enable_monitor(EditorModel& model, std::uint32_t shadow_threads);
void disable_monitor(EditorModel& model);
void service_monitor(EditorModel& model);
bool start_network_session(EditorModel& model);
void stop_network_session(EditorModel& model);
void restart_network_session(EditorModel& model);
void apply_session_requests(EditorModel& model, const SessionHudRequests& requests);
const SceneHooks* hooks_of_viewed_scene(const EditorModel& model);
bool two_peer_view_active(const EditorModel& model);
bool scene_waits_for_input(const EditorModel& model);
void apply_scene_hook_input(EditorModel& model, const ViewportInput* input);
void apply_hud_output(EditorModel& model, const HudOutput& output);
const sim::SceneState& viewed_state(const EditorModel& model);
const sim::SceneDefinition& viewed_scene(const EditorModel& model);
HudReadout hud_readout_of(const EditorModel& model);
HistoryReadout history_readout(const EditorModel& model);
void apply_scene_history_default(EditorModel& model);
std::optional<std::uint64_t> viewed_state_hash(const EditorModel& model);

}
