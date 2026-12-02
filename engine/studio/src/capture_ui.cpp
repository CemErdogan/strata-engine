#include "strata/studio/capture_ui.h"

#include <SFML/Graphics/RenderTexture.hpp>
#include <SFML/System/Time.hpp>
#include <SFML/Window/Window.hpp>
#include <imgui-SFML.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>

#include "editor.h"
#include "editor_model.h"
#include "imgui_setup.h"
#include "strata/ecs/tick_timing.h"
#include "strata/render/frame_target.h"
#include "strata/render/png_writer.h"
#include "strata/sim/fixed_step_loop.h"
#include <optional>

namespace strata::studio {
namespace {

constexpr std::array<std::string_view, 15> panel_names = {"viewport",         "console",           "statistics",
                                                         "scene-launcher",   "entity-inspector",  "archetype-browser",
                                                         "benchmark-runner",  "schedule-graph",
                                                         "job-timeline",      "replay-scrubber",
                                                         "determinism-monitor", "snapshot-inspector", "physics-debug",
                                                         "network-simulator", "shortcuts"};
constexpr int warm_up_frames = 8;
constexpr int focus_frame = 4;
constexpr int roundtrip_enter_frame = 5;
constexpr int roundtrip_leave_frame = 9;
constexpr int roundtrip_extra_frames = 6;
constexpr float fixed_delta_seconds = 1.0F / 60.0F;
constexpr std::size_t synthetic_sample_count = 240;
constexpr double synthetic_frame_base_ms = 16.2;
constexpr double synthetic_frame_spread_ms = 1.1;
constexpr double synthetic_spike_ms = 5.5;
constexpr std::uint64_t synthetic_spike_period = 37;
constexpr double synthetic_tick_base_ms = 0.012;
constexpr double synthetic_tick_spread_ms = 0.006;
constexpr std::uint32_t synthetic_lane_count = 4;
constexpr std::uint32_t synthetic_history_ticks = 6;
constexpr std::uint64_t synthetic_tick_origin_ns = 5'000'000;
constexpr std::uint64_t synthetic_tick_pitch_ns = 4'000'000;
constexpr std::uint64_t synthetic_leaf_base_ns = 70'000;
constexpr std::uint64_t synthetic_leaf_spread_ns = 60'000;
constexpr std::uint64_t synthetic_stage_gap_ns = 12'000;
constexpr std::uint64_t synthetic_apply_ns = 60'000;

std::uint64_t mix(std::uint64_t value) {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D0495FA2E5A5BBULL;
    return value ^ (value >> 31);
}

double unit_interval(std::uint64_t seed, std::uint64_t stream, std::uint64_t index) {
    const std::uint64_t bits = mix(mix(seed ^ (stream * 0xD1B54A32D192ED03ULL)) + index);
    return static_cast<double>(bits >> 11) * (1.0 / 9007199254740992.0);
}

void fill_synthetic_timing(EditorModel& model, std::uint64_t seed) {
    for (std::uint64_t index = 0; index < synthetic_sample_count; ++index) {
        double frame = synthetic_frame_base_ms + synthetic_frame_spread_ms * unit_interval(seed, 1, index);
        if (index % synthetic_spike_period == synthetic_spike_period - 1) {
            frame += synthetic_spike_ms;
        }
        model.frame_ms.push(frame);
        model.tick_ms.push(synthetic_tick_base_ms + synthetic_tick_spread_ms * unit_interval(seed, 2, index));
    }
}

ecs::TickTiming synthetic_tick_timing(const ecs::ScheduleLayout& layout, std::uint64_t tick, std::uint64_t seed,
                                      std::uint64_t slot) {
    ecs::TickTiming timing;
    timing.tick = tick;
    timing.thread_count = synthetic_lane_count;
    timing.valid = true;
    timing.lanes.resize(synthetic_lane_count);
    std::array<std::uint64_t, synthetic_lane_count> lane_free{};
    std::uint64_t cursor = synthetic_tick_origin_ns + slot * synthetic_tick_pitch_ns;
    for (std::uint32_t stage_index = 0; stage_index < layout.stages.size(); ++stage_index) {
        const std::uint64_t stage_begin = cursor;
        lane_free.fill(stage_begin);
        for (const std::uint32_t system : layout.stages[stage_index].systems) {
            std::uint32_t home = 0;
            for (std::uint32_t lane = 1; lane < synthetic_lane_count; ++lane) {
                if (lane_free[lane] < lane_free[home]) {
                    home = lane;
                }
            }
            const std::uint64_t task_begin = lane_free[home];
            const std::uint64_t leaf_count = 2 + static_cast<std::uint64_t>(unit_interval(seed, 3 + system, slot) * 3.0);
            std::uint64_t task_end = task_begin;
            for (std::uint64_t leaf = 0; leaf < leaf_count; ++leaf) {
                const std::uint32_t lane = static_cast<std::uint32_t>((home + leaf) % synthetic_lane_count);
                const std::uint64_t length =
                    synthetic_leaf_base_ns +
                    static_cast<std::uint64_t>(unit_interval(seed, 100 + system, slot * 64 + leaf) *
                                               static_cast<double>(synthetic_leaf_spread_ns));
                const std::uint64_t begin = std::max(lane_free[lane], task_begin + 1'500);
                lane_free[lane] = begin + length;
                task_end = std::max(task_end, lane_free[lane]);
                timing.lanes[lane].push_back(
                    jobs::TimingEvent{ecs::system_job_label(system).id, lane, begin, begin + length});
            }
            timing.lanes[home].push_back(
                jobs::TimingEvent{ecs::system_job_label(system).id, home, task_begin, task_end + 800});
            lane_free[home] = task_end + 800;
        }
        std::uint64_t stage_end = stage_begin;
        for (const std::uint64_t value : lane_free) {
            stage_end = std::max(stage_end, value);
        }
        timing.stages.push_back(ecs::StageSpan{stage_index, stage_begin, stage_end});
        cursor = stage_end + synthetic_stage_gap_ns;
    }
    timing.apply_begin_ns = cursor;
    timing.apply_end_ns = cursor + synthetic_apply_ns;
    return timing;
}

void fill_synthetic_timeline(EditorModel& model, std::uint64_t seed) {
    if (!model.state.simulation) {
        return;
    }
    const ecs::ScheduleLayout& layout = model.state.simulation->scheduler().layout();
    for (std::uint32_t slot = 0; slot < synthetic_history_ticks; ++slot) {
        const std::uint64_t newest = std::max<std::uint64_t>(model.state.tick, synthetic_history_ticks - 1);
        const std::uint64_t tick = newest + 1 + slot - synthetic_history_ticks;
        model.timing_history.push_back(synthetic_tick_timing(layout, tick, seed, slot));
    }
}

sim::BenchResult synthetic_result(sim::Architecture architecture, std::uint32_t entities, std::uint64_t seed) {
    constexpr std::array<double, 3> nanoseconds_per_entity = {38.0, 17.0, 6.5};
    constexpr std::array<double, 3> payload_bytes = {112.0, 56.0, 44.0};
    constexpr std::array<double, 3> fill = {0.82, 0.74, 0.9};
    constexpr std::uint32_t runs = 2;
    constexpr std::uint32_t ticks = 24;
    const std::size_t index = static_cast<std::size_t>(architecture);
    sim::BenchResult result;
    result.settings.workload = sim::WorkloadId::w2_particles;
    result.settings.architecture = architecture;
    result.settings.entities = entities;
    result.settings.threads = 1;
    result.settings.warmup_ticks = 20;
    result.settings.measured_ticks = ticks;
    result.settings.runs = runs;
    result.settings.seed = seed;
    for (std::uint32_t run = 0; run < runs; ++run) {
        for (std::uint32_t tick = 0; tick < ticks; ++tick) {
            const double jitter = 1.0 + 0.12 * unit_interval(seed, index * 1000 + entities, run * ticks + tick);
            result.samples.push_back(sim::BenchSample{run, tick, entities,
                                                      nanoseconds_per_entity[index] * static_cast<double>(entities) *
                                                          jitter * 1.0e-6});
        }
    }
    result.storage.entities = entities;
    result.storage.payload_bytes = static_cast<std::size_t>(payload_bytes[index] * static_cast<double>(entities));
    result.storage.reserved_bytes = static_cast<std::size_t>(static_cast<double>(result.storage.payload_bytes) / fill[index]);
    result.storage.container_count = 1;
    result.storage.fill_ratio = fill[index];
    return result;
}

std::vector<sim::BenchResult> synthetic_benchmark_results(std::uint64_t seed) {
    constexpr std::array<std::uint32_t, 3> entity_counts = {1000, 10000, 100000};
    std::vector<sim::BenchResult> results;
    for (const std::uint32_t entities : entity_counts) {
        for (const sim::Architecture architecture :
             {sim::Architecture::oop, sim::Architecture::entt, sim::Architecture::strata}) {
            results.push_back(synthetic_result(architecture, entities, seed));
        }
    }
    return results;
}

constexpr std::uint32_t capture_shadow_threads = 8;
constexpr net::NetworkConditions capture_network_conditions{120, 30, 0.05, 1.0};

void run_network_capture(EditorModel& model, std::uint64_t seed, std::uint64_t frames) {
    model.network.draft.seed = seed;
    model.network.draft.conditions = capture_network_conditions;
    start_network_session(model);
    for (std::uint64_t frame = 0; frame < frames; ++frame) {
        model.network.step();
    }
}
constexpr std::uint64_t capture_rewind_ticks = 8;

bool needs_history(std::string_view panel) {
    return panel == "replay-scrubber" || panel == "determinism-monitor" || panel == "snapshot-inspector";
}

void prepare_history_capture(EditorModel& model, std::string_view panel, std::uint32_t shadow_threads) {
    if (shadow_threads > 0) {
        enable_monitor(model, shadow_threads);
    }
    if (!needs_history(panel)) {
        return;
    }
    set_history_enabled(model, true);
    if (panel == "determinism-monitor") {
        enable_monitor(model, capture_shadow_threads);
    }
    if (panel == "replay-scrubber") {
        start_recording(model);
    }
}

void run_capture_ticks(EditorModel& model, std::string_view panel, std::uint64_t ticks) {
    if (model.network.active()) {
        for (std::uint64_t tick = 0; tick < ticks; ++tick) {
            model.network.step();
        }
        return;
    }
    if (!needs_history(panel) && !model.monitor.enabled()) {
        sim::run_fixed_steps(current_scene(model), model.state, ticks);
        return;
    }
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        step_tick(model);
        service_monitor(model);
    }
}

void finish_history_capture(EditorModel& model, std::string_view panel) {
    if (panel == "replay-scrubber" && model.state.tick >= capture_rewind_ticks) {
        scrub_to_tick(model, model.state.tick - capture_rewind_ticks);
    }
    service_monitor(model);
}

std::string_view window_title_for(std::string_view panel) {
    if (panel == "viewport") {
        return "Viewport";
    }
    if (panel == "console") {
        return "Console";
    }
    if (panel == "scene-launcher") {
        return "Scene Launcher";
    }
    if (panel == "entity-inspector") {
        return "Entity Inspector";
    }
    if (panel == "archetype-browser") {
        return "Archetype Browser";
    }
    if (panel == "benchmark-runner") {
        return "Benchmark Runner";
    }
    if (panel == "schedule-graph") {
        return "Schedule Graph";
    }
    if (panel == "job-timeline") {
        return "Job Timeline";
    }
    if (panel == "replay-scrubber") {
        return "Replay Scrubber";
    }
    if (panel == "determinism-monitor") {
        return "Determinism Monitor";
    }
    if (panel == "snapshot-inspector") {
        return "Snapshot Inspector";
    }
    if (panel == "physics-debug") {
        return "Physics Debug";
    }
    if (panel == "network-simulator") {
        return "Network Simulator";
    }
    if (panel == "shortcuts") {
        return "Keyboard Shortcuts";
    }
    return "Statistics";
}

bool is_known_panel(std::string_view panel) {
    for (const std::string_view name : panel_names) {
        if (name == panel) {
            return true;
        }
    }
    return false;
}

}

std::span<const std::string_view> capturable_panels() noexcept {
    return panel_names;
}

std::expected<void, std::string> capture_ui(const CaptureOptions& options) {
    if (!is_known_panel(options.panel)) {
        return std::unexpected("unknown panel '" + options.panel + "'");
    }
    if (options.catalog == nullptr) {
        return std::unexpected("no scene catalog was provided");
    }
    const sim::SceneCatalog& catalog = *options.catalog;
    const std::optional<std::size_t> found_scene = catalog.index_of(options.scene);
    if (!found_scene) {
        return std::unexpected("unknown scene '" + options.scene + "'");
    }
    if (options.play_mode != "off" && options.play_mode != "on" && options.play_mode != "roundtrip") {
        return std::unexpected("play mode must be off, on or roundtrip");
    }
    const std::size_t scene_index = *found_scene;
    std::vector<double> parameter_values = sim::default_parameter_values(catalog[scene_index]);
    for (const auto& [name, value] : options.parameters) {
        bool known = false;
        for (std::size_t index = 0; index < catalog[scene_index].parameters.size(); ++index) {
            if (catalog[scene_index].parameters[index].name == name) {
                parameter_values[index] = value;
                known = true;
            }
        }
        if (!known) {
            return std::unexpected("scene '" + options.scene + "' has no parameter '" + name + "'");
        }
    }

    render::FrameTarget screen(options.width, options.height);
    auto native = screen.native_texture();
    if (!native) {
        return std::unexpected(native.error());
    }
    sf::RenderTexture& texture = **native;
    sf::Window detached_window;
    if (!ImGui::SFML::Init(detached_window, texture, false)) {
        return std::unexpected("cannot initialise the ImGui platform backend");
    }
    if (!configure_imgui(nullptr, options.look)) {
        destroy_plot_context();
        ImGui::SFML::Shutdown();
        return std::unexpected("cannot load the bundled editor font from " + font_path());
    }

    core::LogBuffer log;
    EditorModel model(log, catalog);
    model.hooks = options.hooks;
    model.workload_factory = options.workload_factory;
    model.seed = options.seed;
    model.seed_field = options.seed;
    model.measure_ticks = false;
    model.synthetic_timing = true;
    model.playing = false;
    log.write(core::LogSeverity::info, "Strata Studio started");
    log.write(core::LogSeverity::warn, "capture mode: timing samples are synthetic and derived from the seed");
    if (const SceneHooks* scene_hooks = find_scene_hooks(model.hooks, catalog[scene_index].name);
        scene_hooks != nullptr && scene_hooks->starts_session) {
        model.network.draft.conditions = capture_network_conditions;
    }
    start_scene(model, scene_index, options.seed, options.entities, parameter_values);
    if (options.panel == "network-simulator") {
        run_network_capture(model, options.seed, options.tick);
    } else {
        prepare_history_capture(model, options.panel, options.shadow_threads);
        run_capture_ticks(model, options.panel, options.tick);
        finish_history_capture(model, options.panel);
    }
    if (options.panel == "entity-inspector") {
        model.selected = lowest_live_entity(model);
    }
    log.write(core::LogSeverity::info, std::format("advanced {} ticks", options.tick));
    fill_synthetic_timing(model, options.seed);
    fill_synthetic_timeline(model, options.seed);

    Editor editor(model, true);
    if (options.panel == "physics-debug") {
        editor.set_physics_debug_toggles(PhysicsDebugToggles{true, true, true, true});
    }
    editor.load_capture_benchmarks(synthetic_benchmark_results(options.seed));
    const bool roundtrip = options.play_mode == "roundtrip";
    const int total_frames = warm_up_frames + (roundtrip ? roundtrip_extra_frames : 0);
    if (options.play_mode == "on") {
        editor.set_play_mode(true);
    }
    if (options.panel == "shortcuts") {
        editor.open_shortcuts();
    }
    for (int frame = 0; frame < total_frames; ++frame) {
        if (frame == focus_frame && options.panel != "shortcuts") {
            editor.request_focus(window_title_for(options.panel));
        }
        if (roundtrip && frame == roundtrip_enter_frame) {
            editor.set_play_mode(true);
        }
        if (roundtrip && frame == roundtrip_leave_frame) {
            editor.set_play_mode(false);
        }
        editor.render_viewport_texture();
        ImGui::SFML::Update(sf::Vector2i(-1, -1), sf::Vector2f(static_cast<float>(options.width), static_cast<float>(options.height)),
                            sf::seconds(fixed_delta_seconds));
        editor.draw();
        texture.clear(sf::Color(15, 17, 22, 255));
        ImGui::SFML::Render(texture);
    }

    auto image = screen.read_back();
    destroy_plot_context();
    ImGui::SFML::Shutdown();
    if (!image) {
        return std::unexpected(image.error());
    }
    return render::write_png(options.out, *image);
}

}
