#include <algorithm>
#include <format>
#include <utility>

#include "editor_model.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/scene_run.h"

namespace strata::studio {
namespace {

constexpr std::uint64_t monitor_catch_up_ticks_per_call = 32;
constexpr std::uint32_t default_shadow_thread_count = 8;

void say(EditorModel& model, core::LogSeverity severity, std::string text) {
    model.log->write(severity, text);
    model.replay.status = std::move(text);
}

void apply_history_to_live(EditorModel& model) {
    const std::uint32_t capacity = model.history.enabled ? model.history.capacity : 0;
    model.state.snapshots = sim::SnapshotSettings{capacity, model.history.mode, true};
    if (model.state.simulation) {
        model.state.simulation->configure_snapshots(model.state.snapshots);
    }
}

ShadowSpec shadow_spec(const EditorModel& model) {
    ShadowSpec spec;
    spec.scene = &current_scene(model);
    spec.seed = model.seed;
    spec.entity_count = model.requested_entities;
    spec.parameters = model.scene_parameters;
    spec.snapshots = sim::SnapshotSettings{model.history.capacity, ecs::SnapshotMode::dirty, true};
    return spec;
}

std::uint64_t live_hash(const EditorModel& model) {
    return sim::scene_state_hash(model.state).value_or(0);
}

void update_input_log(EditorModel& model, const sim::InputFrame& applied, std::uint64_t tick_before, bool from_log) {
    ReplayState& replay = model.replay;
    const std::uint64_t tick_after = tick_before + 1;
    if (from_log) {
        replay.high_water = std::max(replay.high_water, tick_after);
        return;
    }
    const sim::InputFrame* existing = logged_input(replay, tick_before);
    const bool same = existing != nullptr ? existing->edits == applied.edits : applied.edits.empty();
    if (same) {
        replay.high_water = std::max(replay.high_water, tick_after);
        return;
    }
    truncate_input_log(replay, tick_before);
    if (!applied.edits.empty()) {
        sim::InputFrame stamped = applied;
        stamped.tick = tick_before;
        replay.input_log.push_back(std::move(stamped));
    }
    replay.high_water = tick_after;
}

void note_playback(EditorModel& model, std::uint64_t hash) {
    ReplayState& replay = model.replay;
    const std::uint64_t tick = model.state.tick;
    if (!replay.playback_divergence && tick < replay.playback_data.hashes.size() &&
        replay.playback_data.hashes[tick] != hash) {
        replay.playback_divergence = sim::Divergence{tick, replay.playback_data.hashes[tick], hash};
        model.log->write(core::LogSeverity::error,
                         std::format("replay diverged from the recording at tick {}", tick));
    }
    if (tick >= replay.playback_data.tick_count()) {
        model.playing = false;
        replay.status = replay.playback_divergence ? "recording finished with a divergence"
                                                    : "recording finished, every hash matched";
    }
}

}

void prepare_tick_input(EditorModel& model) {
    ReplayState& replay = model.replay;
    if (replay.playback && model.state.tick < replay.playback_data.frames.size()) {
        model.state.pending_input = replay.playback_data.frames[model.state.tick];
        return;
    }
    if (model.state.tick < replay.high_water && model.state.pending_input.edits.empty()) {
        if (const sim::InputFrame* logged = logged_input(replay, model.state.tick)) {
            model.state.pending_input = *logged;
        }
    }
}

void note_completed_tick(EditorModel& model, const sim::InputFrame& applied, std::uint64_t tick_before,
                         bool from_log) {
    update_input_log(model, applied, tick_before, from_log);
    const bool needs_hash = model.replay.recording || model.replay.playback ||
                            (model.monitor.enabled() && model.monitor.has_shadow() &&
                             model.monitor.shadow_tick() == tick_before);
    if (!needs_hash) {
        return;
    }
    const std::uint64_t hash = live_hash(model);
    if (model.replay.recording) {
        model.replay.recording_data.frames.push_back(applied);
        model.replay.recording_data.hashes.push_back(hash);
    }
    if (model.replay.playback) {
        note_playback(model, hash);
    }
    if (model.monitor.enabled() && model.monitor.has_shadow() && model.monitor.shadow_tick() == tick_before) {
        model.monitor.step(applied);
        model.monitor.record_comparison(hash);
    }
}

void apply_scene_history_default(EditorModel& model) {
    HistorySettings& history = model.history;
    const SceneHooks* hooks = find_scene_hooks(model.hooks, current_scene(model).name);
    const std::uint32_t depth = hooks != nullptr ? hooks->history_depth : 0U;
    const std::uint32_t limit = hooks != nullptr ? hooks->history_entity_limit : 0U;
    if (limit > 0 && model.requested_entities > limit) {
        history.held_off = history.held_off || history.enabled;
        history.enabled = false;
        return;
    }
    if (history.held_off) {
        history.held_off = false;
        history.enabled = history.chosen_by_user;
    }
    if (depth > 0 && !history.chosen_by_user) {
        history.enabled = true;
        history.capacity = depth;
        history.from_scene = true;
        return;
    }
    if (history.from_scene) {
        history.enabled = false;
        history.capacity = default_history_capacity;
        history.from_scene = false;
    }
}

HistoryReadout history_readout(const EditorModel& model) {
    const ReplayView view = build_replay_view(model.state, model.replay, model.history);
    HistoryReadout readout;
    readout.enabled = view.history_enabled;
    readout.has_ring = view.ring_oldest.has_value();
    readout.playing = model.playing;
    readout.capacity = view.capacity;
    readout.occupancy = view.occupancy;
    readout.tick = view.tick;
    readout.ring_oldest = view.ring_oldest.value_or(view.tick);
    readout.ring_newest = view.ring_newest.value_or(view.tick);
    readout.high_water = view.high_water;
    readout.rewound = view.tick < view.high_water;
    const ecs::SnapshotRing* ring = model.state.simulation ? model.state.simulation->snapshot_ring() : nullptr;
    if (ring != nullptr) {
        const ecs::SnapshotPoolStats pool = ring->pool_stats();
        readout.live_bytes = pool.live_block_bytes;
        readout.reserved_bytes = pool.reserved_bytes;
    }
    return readout;
}

void set_history_enabled(EditorModel& model, bool enabled) {
    if (model.history.enabled == enabled) {
        return;
    }
    model.history.chosen_by_user = true;
    model.history.from_scene = false;
    model.history.held_off = false;
    model.history.enabled = enabled;
    apply_history_to_live(model);
}

void set_history_capacity(EditorModel& model, std::uint32_t capacity) {
    if (model.history.capacity == capacity) {
        return;
    }
    model.history.chosen_by_user = true;
    model.history.from_scene = false;
    model.history.capacity = capacity;
    apply_history_to_live(model);
}

void set_history_mode(EditorModel& model, ecs::SnapshotMode mode) {
    if (model.history.mode == mode) {
        return;
    }
    model.history.mode = mode;
    apply_history_to_live(model);
}

bool rewind_to_tick(EditorModel& model, std::uint64_t tick) {
    if (!model.history.enabled || !model.state.simulation || tick > model.state.tick) {
        return false;
    }
    const ecs::SnapshotRing* ring = model.state.simulation->snapshot_ring();
    if (ring == nullptr || !ring->holds(tick) || !sim::restore_scene_to_tick(model.state, tick)) {
        return false;
    }
    model.state.pending_input = sim::InputFrame{};
    ++model.world_epoch;
    ReplayState& replay = model.replay;
    if (replay.recording) {
        replay.recording_data.frames.resize(tick);
        replay.recording_data.hashes.resize(tick + 1);
    }
    if (replay.playback_divergence && replay.playback_divergence->tick > tick) {
        replay.playback_divergence.reset();
    }
    model.monitor.rewind(tick);
    return true;
}

bool jump_to_tick(EditorModel& model, std::uint64_t tick) {
    if (!model.state.simulation) {
        return false;
    }
    if (tick == model.state.tick) {
        return true;
    }
    if (tick < model.state.tick) {
        return rewind_to_tick(model, tick);
    }
    if (tick > std::max(model.replay.high_water, model.state.tick)) {
        return false;
    }
    const sim::SceneDefinition& scene = current_scene(model);
    ++model.world_epoch;
    while (model.state.tick < tick) {
        const std::uint64_t tick_before = model.state.tick;
        const sim::InputFrame* logged = logged_input(model.replay, tick_before);
        model.state.pending_input = logged != nullptr ? *logged : sim::InputFrame{};
        const sim::InputFrame applied = sim::step_scene_tick(scene, model.state);
        note_completed_tick(model, applied, tick_before, true);
    }
    return true;
}

bool scrub_to_tick(EditorModel& model, std::uint64_t tick) {
    model.playing = false;
    return jump_to_tick(model, tick);
}

bool step_back(EditorModel& model) {
    if (model.state.tick == 0) {
        return false;
    }
    return scrub_to_tick(model, model.state.tick - 1);
}

void start_recording(EditorModel& model) {
    if (model.state.tick != 0 || model.state.simulation == nullptr || model.replay.playback) {
        restart_scene(model);
    }
    const sim::SceneDefinition& scene = current_scene(model);
    model.replay.recording_data = sim::begin_recording(scene, model.state);
    model.replay.recording = true;
    say(model, core::LogSeverity::info, "recording started at tick 0");
}

void stop_recording(EditorModel& model) {
    if (!model.replay.recording) {
        return;
    }
    model.replay.recording = false;
    say(model, core::LogSeverity::info,
        std::format("recording stopped after {} ticks", model.replay.recording_data.tick_count()));
}

bool save_current_recording(EditorModel& model) {
    if (model.replay.recording_data.scene.empty()) {
        say(model, core::LogSeverity::warn, "nothing recorded yet");
        return false;
    }
    const auto saved = sim::save_recording(model.replay.file_path, model.replay.recording_data);
    if (!saved) {
        say(model, core::LogSeverity::error, "cannot save recording: " + saved.error());
        return false;
    }
    say(model, core::LogSeverity::info,
        std::format("saved {} ticks to {}", model.replay.recording_data.tick_count(), model.replay.file_path));
    return true;
}

bool load_recording_file(EditorModel& model) {
    const std::string path = model.replay.file_path;
    auto loaded = sim::load_recording(path);
    if (!loaded) {
        say(model, core::LogSeverity::error, "cannot load recording: " + loaded.error());
        return false;
    }
    const auto spec = sim::replay_spec(*model.catalog, *loaded);
    if (!spec) {
        say(model, core::LogSeverity::error, "cannot replay recording: " + spec.error());
        return false;
    }
    if (const auto warning = sim::recording_identity_warning(*loaded)) {
        say(model, core::LogSeverity::warn, *warning);
    }
    const std::size_t index = model.catalog->index_of(spec->scene).value_or(0);
    start_scene(model, index, spec->seed, spec->entity_count, spec->parameters);
    sim::ensure_simulation(*spec->scene, model.state);
    if (auto edits = sim::check_recorded_edits(*model.state.simulation, *loaded); !edits) {
        say(model, core::LogSeverity::error, "cannot replay recording: " + edits.error());
        return false;
    }
    model.replay.playback_data = std::move(*loaded);
    model.replay.playback = true;
    model.playing = true;
    say(model, core::LogSeverity::info,
        std::format("replaying {} ticks of scene '{}' from {}", model.replay.playback_data.tick_count(),
                    spec->scene->name, path));
    return true;
}

void stop_playback(EditorModel& model) {
    model.replay.playback = false;
    model.replay.playback_divergence.reset();
    model.replay.status = "playback stopped";
}

std::uint32_t default_shadow_threads(const EditorModel& model) {
    return model.threads == default_shadow_thread_count ? 1U : default_shadow_thread_count;
}

void enable_monitor(EditorModel& model, std::uint32_t shadow_threads) {
    model.monitor.enable(shadow_threads);
    model.log->write(core::LogSeverity::info,
                     std::format("determinism monitor on: shadow world with {} threads", model.monitor.threads()));
}

void disable_monitor(EditorModel& model) {
    model.monitor.disable();
    model.log->write(core::LogSeverity::info, "determinism monitor off");
}

void service_monitor(EditorModel& model) {
    DeterminismMonitor& monitor = model.monitor;
    if (!monitor.enabled() || !model.state.simulation) {
        return;
    }
    monitor.ensure_shadow(shadow_spec(model));
    if (monitor.shadow_tick() > model.state.tick) {
        monitor.rewind(model.state.tick);
        monitor.ensure_shadow(shadow_spec(model));
    }
    std::uint64_t budget = monitor_catch_up_ticks_per_call;
    while (monitor.shadow_tick() < model.state.tick && budget > 0) {
        const sim::InputFrame* logged = logged_input(model.replay, monitor.shadow_tick());
        monitor.step(logged != nullptr ? *logged : sim::InputFrame{});
        --budget;
    }
    if (monitor.shadow_tick() == model.state.tick) {
        monitor.record_comparison(live_hash(model));
    }
}

}
