#include "editor_model.h"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

#include "strata/core/machine_info.h"
#include "strata/core/stopwatch.h"
#include "strata/jobs/pool_options.h"
#include "strata/sim/fixed_step_loop.h"

namespace strata::studio {
namespace {

constexpr std::uint32_t max_ticks_per_frame = 8;
constexpr std::uint64_t rewind_jump_ticks = 120;

std::vector<std::uint32_t> build_thread_choices() {
    const core::MachineInfo machine = core::read_machine_info();
    std::vector<std::uint32_t> choices = {1, 2, 4, machine.performance_cores, machine.logical_cpus};
    choices.erase(std::remove(choices.begin(), choices.end(), 0U), choices.end());
    std::sort(choices.begin(), choices.end());
    choices.erase(std::unique(choices.begin(), choices.end()), choices.end());
    return choices;
}

void log_message(EditorModel& model, core::LogSeverity severity, const std::string& text) {
    model.log->write(severity, text);
}

void remember_tick_timing(EditorModel& model) {
    if (!model.state.simulation) {
        return;
    }
    const ecs::Scheduler& scheduler = model.state.simulation->scheduler();
    if (!scheduler.timing_capture()) {
        return;
    }
    const ecs::TickTiming& latest = scheduler.last_tick_timing();
    if (!latest.valid || (!model.timing_history.empty() && model.timing_history.back().tick == latest.tick)) {
        return;
    }
    if (model.timing_history.size() == timing_history_capacity) {
        model.timing_history.erase(model.timing_history.begin());
    }
    model.timing_history.push_back(latest);
}

void attach_pool(EditorModel& model) {
    if (!model.pool || model.pool->thread_count() != model.threads) {
        jobs::PoolOptions options;
        options.thread_count = model.threads;
        options.record_timing = false;
        model.pool = std::make_unique<jobs::ThreadPool>(options);
    }
    model.state.threads = model.threads;
    model.state.pool = model.pool.get();
}

}

EditorModel::EditorModel(core::LogBuffer& log_buffer, const sim::SceneCatalog& scene_catalog)
    : log{&log_buffer}, catalog(&scene_catalog), thread_choices(build_thread_choices()) {}

const sim::SceneDefinition& current_scene(const EditorModel& model) {
    return (*model.catalog)[model.scene_index];
}

void restart_scene(EditorModel& model) {
    stop_network_session(model);
    apply_scene_history_default(model);
    const SceneHooks* scene_hooks = find_scene_hooks(model.hooks, current_scene(model).name);
    model.hud_flags = scene_hooks != nullptr ? scene_hooks->default_hud_flags : 0U;
    model.history_scrubbing = false;
    model.state = sim::SceneState{};
    model.timing_history.clear();
    model.replay = ReplayState{.file_path = model.replay.file_path};
    model.monitor.reset();
    model.state.seed = model.seed;
    if (model.history.enabled) {
        model.state.snapshots = sim::SnapshotSettings{model.history.capacity, model.history.mode, true};
    }
    attach_pool(model);
    model.state.entity_count = model.requested_entities;
    model.state.parameters = model.scene_parameters;
    model.selected = ecs::null_entity;
    model.accumulator_seconds = 0.0;
    model.catch_up.reset();
    ++model.world_epoch;
    log_message(model, core::LogSeverity::info,
                std::format("scene '{}' started: seed={} threads={}", current_scene(model).name,
                            model.seed, model.threads));
    const SceneHooks* hooks = find_scene_hooks(model.hooks, current_scene(model).name);
    if (hooks != nullptr && hooks->starts_session && current_scene(model).player_inputs != nullptr) {
        model.network.draft.seed = model.seed;
        start_network_session(model);
    }
}

void select_scene(EditorModel& model, std::size_t index) {
    const std::size_t count = model.catalog->size();
    model.scene_index = std::min(index, count - 1);
    model.requested_entities = 0;
    model.scene_parameters = sim::default_parameter_values(current_scene(model));
    restart_scene(model);
}

void start_scene(EditorModel& model, std::size_t index, std::uint64_t seed, std::uint32_t entities,
                 std::vector<double> parameters) {
    const std::size_t count = model.catalog->size();
    model.scene_index = std::min(index, count - 1);
    model.seed = seed;
    model.seed_field = seed;
    model.requested_entities = entities;
    model.scene_parameters = std::move(parameters);
    restart_scene(model);
}

bool selection_alive(const EditorModel& model) noexcept {
    return model.state.simulation && !model.selected.is_null() &&
           model.state.simulation->world().alive(model.selected);
}

ecs::Entity lowest_live_entity(const EditorModel& model) noexcept {
    if (!model.state.simulation) {
        return ecs::null_entity;
    }
    const auto records = model.state.simulation->world().entity_table().records();
    for (std::uint32_t index = 0; index < records.size(); ++index) {
        if (records[index].archetype != ecs::dead_archetype) {
            return ecs::Entity{index, records[index].generation};
        }
    }
    return ecs::null_entity;
}

std::string component_label(const EditorModel& model, ecs::ComponentId id) {
    if (model.state.simulation) {
        if (const ecs::ComponentReflection* reflection = model.state.simulation->reflection().find(id)) {
            return std::string(reflection->name);
        }
        if (id < model.state.simulation->world().components().count()) {
            std::string_view name = model.state.simulation->world().components().info(id).key.name;
            const std::size_t separator = name.rfind("::");
            return std::string(separator == std::string_view::npos ? name : name.substr(separator + 2));
        }
    }
    return "component " + std::to_string(id);
}

void apply_seed(EditorModel& model, std::uint64_t seed) {
    model.seed = seed;
    model.seed_field = seed;
    restart_scene(model);
}

void set_threads(EditorModel& model, std::uint32_t threads) {
    model.threads = threads;
    attach_pool(model);
    log_message(model, core::LogSeverity::info, std::format("thread count set to {}", threads));
}

void cycle_threads(EditorModel& model) {
    const auto found = std::find(model.thread_choices.begin(), model.thread_choices.end(), model.threads);
    std::size_t next = 0;
    if (found != model.thread_choices.end()) {
        next = (static_cast<std::size_t>(found - model.thread_choices.begin()) + 1) %
               model.thread_choices.size();
    }
    set_threads(model, model.thread_choices[next]);
}

void apply_timing_capture(EditorModel& model) {
    const bool enabled = model.timing_wanted && !model.synthetic_timing;
    if (model.pool) {
        model.pool->set_timing_enabled(enabled);
    }
    if (model.state.simulation) {
        model.state.simulation->scheduler().set_timing_capture(enabled);
    }
}

void step_tick(EditorModel& model) {
    if (model.network.active()) {
        if (model.measure_ticks) {
            core::Stopwatch watch;
            model.network.step();
            model.tick_ms.push(watch.elapsed_ms());
        } else {
            model.network.step();
        }
        return;
    }
    const sim::SceneDefinition& scene = current_scene(model);
    if (model.timing_wanted && !model.synthetic_timing) {
        sim::ensure_simulation(scene, model.state);
    }
    apply_timing_capture(model);
    sim::ensure_simulation(scene, model.state);
    prepare_tick_input(model);
    const std::uint64_t tick_before = model.state.tick;
    sim::InputFrame applied;
    if (model.measure_ticks) {
        core::Stopwatch watch;
        applied = sim::step_scene_tick(scene, model.state);
        model.tick_ms.push(watch.elapsed_ms());
    } else {
        applied = sim::step_scene_tick(scene, model.state);
    }
    remember_tick_timing(model);
    note_completed_tick(model, applied, tick_before, false);
}

bool start_network_session(EditorModel& model) {
    const sim::SceneDefinition& scene = current_scene(model);
    const std::string_view session_scene = scene.player_inputs != nullptr ? scene.name : network_scene_name;
    auto started = model.network.start(*model.catalog, model.threads, session_scene);
    ++model.world_epoch;
    if (!started) {
        log_message(model, core::LogSeverity::error, "network session failed to start: " + started.error());
        return false;
    }
    const SceneHooks* hooks = find_scene_hooks(model.hooks, session_scene);
    model.network.set_player_entity(hooks != nullptr ? hooks->player_entity : nullptr);
    const net::NetworkConditions& conditions = model.network.draft.conditions;
    const std::string scene_note = session_scene == network_scene_name ? std::string() : std::format(" on '{}'", session_scene);
    log_message(model, core::LogSeverity::info,
                std::format("network session started{}: seed={} latency={} ms jitter={} ms loss={:.3f}", scene_note,
                            model.network.draft.seed, conditions.latency_ms, conditions.jitter_ms, conditions.loss));
    return true;
}

void stop_network_session(EditorModel& model) {
    if (!model.network.active()) {
        return;
    }
    model.network.stop();
    ++model.world_epoch;
    log_message(model, core::LogSeverity::info, "network session stopped");
}

void restart_network_session(EditorModel& model) {
    start_network_session(model);
}

void apply_session_requests(EditorModel& model, const SessionHudRequests& requests) {
    if (requests.second_player_keys) {
        model.network.draft.second_player_keys = *requests.second_player_keys;
    }
    if (requests.conditions) {
        model.network.set_conditions(*requests.conditions);
    }
    if (requests.restart) {
        restart_network_session(model);
    }
}

const SceneHooks* hooks_of_viewed_scene(const EditorModel& model) {
    return find_scene_hooks(model.hooks, viewed_scene(model).name);
}

bool two_peer_view_active(const EditorModel& model) {
    if (!model.network.active()) {
        return false;
    }
    const SceneHooks* hooks = hooks_of_viewed_scene(model);
    return hooks != nullptr && hooks->two_peer_view;
}

namespace {

void resume_from_viewed_tick(EditorModel& model, bool discard_future) {
    if (discard_future && !model.replay.playback) {
        truncate_input_log(model.replay, model.state.tick);
        model.replay.high_water = model.state.tick;
    }
    model.playing = true;
}

void apply_history_keys(EditorModel& model, const ViewportInput& input, const SceneHooks& hooks) {
    if (!model.history.enabled || !model.state.simulation || input.modifier_down) {
        return;
    }
    if (input.down(HookKey::left)) {
        step_back(model);
        model.history_scrubbing = true;
    } else if (model.history_scrubbing) {
        model.history_scrubbing = false;
        if (hooks.resume_after_scrub) {
            resume_from_viewed_tick(model, hooks.discard_future_after_scrub);
        }
    }
    if (input.down(HookKey::right)) {
        const ReplayView view = build_replay_view(model.state, model.replay, model.history);
        if (view.can_step_forward) {
            scrub_to_tick(model, view.tick + 1);
        }
    }
    if (input.pressed(HookKey::q)) {
        const ReplayView view = build_replay_view(model.state, model.replay, model.history);
        const std::uint64_t oldest = view.ring_oldest.value_or(view.tick);
        const std::uint64_t target = view.tick > rewind_jump_ticks ? view.tick - rewind_jump_ticks : 0;
        scrub_to_tick(model, std::max(target, oldest));
    }
    if (input.pressed(HookKey::e)) {
        resume_from_viewed_tick(model, hooks.discard_future_after_scrub);
    }
}

}

void apply_hud_output(EditorModel& model, const HudOutput& output) {
    if (model.network.active()) {
        return;
    }
    if (output.hud_flags) {
        model.hud_flags = *output.hud_flags;
    }
    if (output.restart_entities && !model.replay.playback) {
        start_scene(model, model.scene_index, model.seed, *output.restart_entities, model.scene_parameters);
        return;
    }
    if (!model.state.simulation || model.replay.playback) {
        return;
    }
    for (const sim::ComponentEdit& edit : output.edits) {
        sim::queue_component_edit(model.state, edit);
    }
}

void apply_scene_hook_input(EditorModel& model, const ViewportInput* input) {
    const SceneHooks* hooks = find_scene_hooks(model.hooks, viewed_scene(model).name);
    if (model.network.active()) {
        std::optional<std::uint64_t> command;
        std::optional<std::uint64_t> second;
        if (hooks != nullptr && hooks->map_player_command != nullptr && input != nullptr) {
            const std::uint64_t chosen = hooks->map_player_command(
                *input, model.network.hook_command().value_or(keep_scripted_command));
            if (chosen != keep_scripted_command) {
                command = chosen;
            }
        }
        if (hooks != nullptr && hooks->map_second_player_command != nullptr && input != nullptr &&
            model.network.draft.second_player_keys) {
            const std::uint64_t chosen = hooks->map_second_player_command(
                *input, model.network.second_hook_command().value_or(keep_scripted_command));
            if (chosen != keep_scripted_command) {
                second = chosen;
            }
        }
        model.network.set_hook_command(command);
        model.network.set_second_hook_command(second);
        return;
    }
    if (hooks != nullptr && hooks->map_hud_flags != nullptr && input != nullptr) {
        model.hud_flags = hooks->map_hud_flags(*input, model.hud_flags);
    }
    if (hooks != nullptr && hooks->map_state_flags != nullptr && input != nullptr && model.state.simulation) {
        model.hud_flags = hooks->map_state_flags(*input, model.state, model.hud_flags);
    }
    if (hooks == nullptr || hooks->map_input == nullptr || input == nullptr || !model.state.simulation ||
        model.replay.playback) {
        return;
    }
    if (hooks->history_keys) {
        apply_history_keys(model, *input, *hooks);
    }
    std::vector<sim::ComponentEdit> edits;
    hooks->map_input(*input, model.state, edits);
    for (const sim::ComponentEdit& edit : edits) {
        sim::queue_component_edit(model.state, edit);
    }
}

const sim::SceneState& viewed_state(const EditorModel& model) {
    if (model.network.active()) {
        return model.network.session()->peer(0).scene_state();
    }
    return model.state;
}

const sim::SceneDefinition& viewed_scene(const EditorModel& model) {
    if (model.network.active()) {
        return *model.network.session()->settings().scene;
    }
    return current_scene(model);
}

std::optional<std::uint64_t> viewed_state_hash(const EditorModel& model) {
    const sim::SceneState& viewed = viewed_state(model);
    if (!viewed.simulation) {
        return std::nullopt;
    }
    StateHashCache& cache = model.hash_cache;
    if (!cache.valid || cache.simulation != viewed.simulation.get() || cache.tick != viewed.tick ||
        cache.epoch != model.world_epoch) {
        cache.simulation = viewed.simulation.get();
        cache.tick = viewed.tick;
        cache.epoch = model.world_epoch;
        cache.value = viewed.simulation->world().state_hash();
        cache.valid = true;
    }
    return cache.value;
}

HudReadout hud_readout_of(const EditorModel& model) {
    HudReadout readout;
    readout.threads = model.threads;
    readout.editor_playing = model.playing;
    const core::SampleSummary ticks = model.tick_ms.summary();
    readout.tick_samples = ticks.count;
    readout.tick_ms_mean = ticks.mean;
    readout.tick_ms_p95 = ticks.p95;
    readout.monitor = monitor_readout(model.monitor, model.state);
    readout.history = history_readout(model);
    const core::SampleSummary frames = model.frame_ms.summary();
    readout.frame.samples = frames.count;
    readout.frame.frame_ms_mean = frames.mean;
    readout.frame.frame_ms_p95 = frames.p95;
    readout.frame.synthetic = model.synthetic_timing;
    const sim::SceneState& viewed = viewed_state(model);
    readout.entities = sim::scene_entity_count(viewed).value_or(0);
    if (const std::optional<std::uint64_t> hash = viewed_state_hash(model); hash) {
        readout.has_state_hash = true;
        readout.state_hash = *hash;
    }
    if (model.state.simulation) {
        const ecs::SnapshotRing* ring = model.state.simulation->snapshot_ring();
        if (ring != nullptr && ring->occupancy() > 0) {
            const ecs::SnapshotSlotStats& newest = ring->slot_stats(ring->occupancy() - 1);
            readout.snapshot.available = true;
            readout.snapshot.dirty_chunk_ratio = newest.dirty_chunk_ratio();
            readout.snapshot.slot_bytes = newest.slot_bytes();
            readout.snapshot.copied_bytes = newest.copied_bytes();
        }
    }
    return readout;
}

float current_time_scale(const EditorModel& model) {
    return time_scale_options[model.time_scale_index];
}

namespace {

constexpr double step_seconds_per_tick = 1.0 / static_cast<double>(sim::ticks_per_second);
constexpr std::uint32_t whole_step_scan_limit = 100000;
constexpr double frame_budget_ms = step_seconds_per_tick * 1000.0;

std::uint32_t whole_steps_in(double accumulator_seconds) {
    std::uint32_t count = 0;
    while (accumulator_seconds >= step_seconds_per_tick && count < whole_step_scan_limit) {
        accumulator_seconds -= step_seconds_per_tick;
        ++count;
    }
    return count;
}

}

double tick_clock_ms(EditorModel& model) {
    if (model.tick_clock.now_ms != nullptr) {
        return model.tick_clock.now_ms(model.tick_clock.context);
    }
    return model.wall_clock.elapsed_ms();
}

float interpolation_alpha(const EditorModel& model) {
    if (!model.playing) {
        return 1.0F;
    }
    const double fraction = model.accumulator_seconds / step_seconds_per_tick;
    return static_cast<float>(std::clamp(fraction, 0.0, 1.0));
}

bool scene_waits_for_input(const EditorModel& model) {
    const sim::SceneDefinition& scene = current_scene(model);
    return scene.waits_for_input != nullptr && model.state.simulation && !model.replay.playback &&
           model.state.pending_input.edits.empty() && model.state.tick >= model.replay.high_water &&
           scene.waits_for_input(*model.state.simulation);
}

void advance_real_time(EditorModel& model, double seconds, TickObserver* observer) {
    if (!model.playing) {
        return;
    }
    if (scene_waits_for_input(model)) {
        model.accumulator_seconds = 0.0;
        return;
    }
    model.accumulator_seconds += seconds * static_cast<double>(current_time_scale(model));
    const std::uint32_t wanted = whole_steps_in(model.accumulator_seconds);
    const std::uint32_t allowed = model.catch_up.allowed_ticks(frame_budget_ms, max_ticks_per_frame);
    const std::uint32_t due = std::min(wanted, allowed);
    for (std::uint32_t step = 0; step < due; ++step) {
        if (observer != nullptr && step + 1 == due) {
            observer->before_final_tick_of_frame(model);
        }
        const double started = tick_clock_ms(model);
        step_tick(model);
        model.catch_up.record_tick_cost(tick_clock_ms(model) - started);
        model.accumulator_seconds -= step_seconds_per_tick;
    }
    double dropped = 0.0;
    const std::uint32_t left = whole_steps_in(model.accumulator_seconds);
    if (left > 0) {
        dropped = static_cast<double>(left) * step_seconds_per_tick;
        model.accumulator_seconds -= dropped;
    }
    model.catch_up.record_frame(static_cast<double>(due) * step_seconds_per_tick, dropped);
}

}
