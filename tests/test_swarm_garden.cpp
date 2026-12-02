#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "editor_model.h"
#include "sample_catalog_fixture.h"
#include "strata/core/log_buffer.h"
#include "strata/core/math_functions.h"
#include "strata/core/stopwatch.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "png_compare.h"
#include "strata/render/camera.h"
#include "strata/render/frame_target.h"
#include "strata/render/png_writer.h"
#include "strata/render/scene_renderer.h"
#include "strata/samples/swarm_garden.h"
#include "strata/samples_ui/swarm_garden_hooks.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/recording.h"
#include "strata/sim/scene_run.h"
#include "strata/studio/capture_ui.h"

namespace {

namespace garden = strata::samples::garden;
using strata::sim::InputFrame;
using strata::sim::Recording;
using strata::sim::SceneRunSpec;
using strata::sim::SceneState;

constexpr double scripted_on = 1.0;
constexpr double scripted_off = 0.0;

std::unique_ptr<strata::jobs::ThreadPool> make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return std::make_unique<strata::jobs::ThreadPool>(options);
}

const strata::sim::SceneDefinition& garden_scene() {
    const strata::sim::SceneDefinition* scene = strata::tests::full_catalog().find(garden::scene_name);
    REQUIRE(scene != nullptr);
    return *scene;
}

SceneRunSpec spec_for(std::uint64_t seed, std::uint32_t agents, double scripted) {
    SceneRunSpec spec;
    spec.scene = &garden_scene();
    spec.seed = seed;
    spec.entity_count = agents;
    spec.parameters = {scripted, 1.0, 40.0};
    return spec;
}

strata::sim::WorldExtent extent_for(std::uint32_t agents) {
    SceneRunSpec spec = spec_for(1, agents, scripted_off);
    SceneState state = strata::sim::make_scene_state(spec, nullptr);
    return garden::extent_of(*state.simulation);
}

InputFrame pointer_frame(std::uint64_t tick, const garden::PointerCommand& command, std::uint32_t agents) {
    InputFrame frame;
    frame.tick = tick;
    frame.edits.push_back(garden::pointer_edit(garden::encode_pointer(command, extent_for(agents))));
    return frame;
}

std::vector<InputFrame> sweeping_pointer_frames(std::uint64_t ticks, std::uint32_t agents) {
    const strata::sim::WorldExtent extent = extent_for(agents);
    std::vector<InputFrame> frames;
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        garden::PointerCommand command;
        const float phase = static_cast<float>(tick) / static_cast<float>(ticks);
        command.x = extent.width * (0.2F + 0.6F * phase);
        command.y = extent.height * (0.5F + 0.25F * strata::core::math::sin(phase * 6.0F));
        command.attract = tick % 40 < 25;
        command.repel = tick % 40 >= 25 && tick % 40 < 35;
        frames.push_back(pointer_frame(tick, command, agents));
    }
    return frames;
}

std::vector<std::uint64_t> hash_stream(const SceneRunSpec& spec, std::uint64_t ticks, std::uint32_t threads,
                                       std::span<const InputFrame> frames = {}) {
    const auto pool = make_pool(threads);
    return strata::sim::record_scene(spec, ticks, pool.get(), frames).hashes;
}

}

TEST_CASE("the garden splits its agents into three prey species and one predator species") {
    constexpr std::uint32_t agents = 2000;
    SceneState state = strata::sim::make_scene_state(spec_for(1, agents, scripted_on), nullptr);
    const garden::Summary summary = garden::summarize(*state.simulation);
    CHECK(summary.agents == agents);
    CHECK(summary.species[garden::predator_species] == agents / garden::predator_period);
    std::uint32_t total = 0;
    for (std::uint32_t species = 0; species < garden::species_count; ++species) {
        CHECK(summary.species[species] > 0);
        total += summary.species[species];
    }
    CHECK(total == agents);
    CHECK(strata::samples::garden::species_of(0) == garden::predator_species);
}

TEST_CASE("the scripted pointer acts from the first ticks and the hash stream does not depend on threads") {
    constexpr std::uint32_t agents = 2000;
    constexpr std::uint64_t ticks = 60;
    const std::vector<std::uint64_t> reference = hash_stream(spec_for(1, agents, scripted_on), ticks, 1);
    const std::vector<std::uint64_t> idle = hash_stream(spec_for(1, agents, scripted_off), ticks, 1);
    REQUIRE(reference.size() == ticks + 1);
    CHECK(reference[1] != idle[1]);
    CHECK(reference[ticks] != idle[ticks]);
    for (const std::uint32_t threads : {2U, 8U, 14U}) {
        INFO("threads " << threads);
        CHECK(hash_stream(spec_for(1, agents, scripted_on), ticks, threads) == reference);
    }
}

TEST_CASE("the parameter list may be shorter than the scene declares") {
    SceneRunSpec explicit_defaults = spec_for(3, 1500, scripted_on);
    SceneRunSpec implicit_defaults = explicit_defaults;
    implicit_defaults.parameters.clear();
    CHECK(hash_stream(explicit_defaults, 20, 1) == hash_stream(implicit_defaults, 20, 1));
}

TEST_CASE("switching the worker count while the scene runs does not change the hash stream") {
    constexpr std::uint32_t agents = 3000;
    constexpr std::uint64_t ticks = 80;
    constexpr std::uint64_t segment = 20;
    const SceneRunSpec spec = spec_for(2, agents, scripted_on);
    const std::vector<InputFrame> frames = sweeping_pointer_frames(ticks, agents);
    const std::vector<std::uint64_t> uninterrupted = hash_stream(spec, ticks, 1, frames);

    std::vector<std::unique_ptr<strata::jobs::ThreadPool>> pools;
    for (const std::uint32_t threads : {1U, 8U, 2U, 14U}) {
        pools.push_back(make_pool(threads));
    }
    SceneState state = strata::sim::make_scene_state(spec, pools[0].get());
    std::vector<std::uint64_t> switched;
    switched.push_back(*strata::sim::scene_state_hash(state));
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        if (tick % segment == 0) {
            const auto& pool = pools[static_cast<std::size_t>(tick / segment)];
            state.pool = pool.get();
            state.threads = pool->thread_count();
        }
        for (const strata::sim::ComponentEdit& edit : frames[tick].edits) {
            strata::sim::queue_component_edit(state, edit);
        }
        static_cast<void>(strata::sim::step_scene_tick(garden_scene(), state));
        switched.push_back(*strata::sim::scene_state_hash(state));
    }
    CHECK(switched == uninterrupted);
}

TEST_CASE("the editor changes the thread count of a running garden without restarting it") {
    constexpr std::uint32_t agents = 2500;
    constexpr std::uint64_t ticks = 45;
    const std::vector<std::uint64_t> reference = hash_stream(spec_for(5, agents, scripted_on), ticks, 1);
    strata::core::LogBuffer log;
    strata::studio::EditorModel model(log, strata::tests::full_catalog());
    model.measure_ticks = false;
    model.playing = false;
    model.threads = 1;
    const std::size_t index = strata::tests::full_catalog().index_of(garden::scene_name).value();
    strata::studio::start_scene(model, index, 5, agents,
                                strata::sim::default_parameter_values(strata::tests::full_catalog()[index]));
    const std::uint64_t epoch = model.world_epoch;
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        if (tick == 15) {
            strata::studio::set_threads(model, 8);
        }
        if (tick == 30) {
            strata::studio::set_threads(model, 2);
        }
        strata::studio::step_tick(model);
        CHECK(*strata::sim::scene_state_hash(model.state) == reference[tick + 1]);
    }
    CHECK(model.world_epoch == epoch);
    CHECK(model.state.tick == ticks);
    CHECK(model.threads == 2);
}

TEST_CASE("a recording that carries pointer input replays to the same hash stream at every thread count") {
    constexpr std::uint32_t agents = 2500;
    constexpr std::uint64_t ticks = 90;
    for (const double scripted : {scripted_off, scripted_on}) {
        INFO("scripted pointer " << scripted);
        const SceneRunSpec spec = spec_for(4, agents, scripted);
        const std::vector<InputFrame> frames = sweeping_pointer_frames(ticks, agents);
        const auto pool = make_pool(4);
        const Recording recording = strata::sim::record_scene(spec, ticks, pool.get(), frames);
        std::size_t frames_with_edits = 0;
        for (const InputFrame& frame : recording.frames) {
            frames_with_edits += frame.edits.empty() ? 0U : 1U;
        }
        CHECK(frames_with_edits == ticks);
        const std::filesystem::path path =
            std::filesystem::temp_directory_path() / ("strata_garden_" + std::to_string(::getpid()) + ".rec");
        REQUIRE(strata::sim::save_recording(path.string(), recording).has_value());
        const auto loaded = strata::sim::load_recording(path.string());
        std::filesystem::remove(path);
        REQUIRE(loaded.has_value());
        for (const std::uint32_t threads : {1U, 8U, 14U}) {
            INFO("threads " << threads);
            const auto replay_pool = make_pool(threads);
            const auto replayed =
                strata::sim::replay_recording(strata::tests::full_catalog(), *loaded, replay_pool.get());
            REQUIRE(replayed.has_value());
            CHECK_FALSE(replayed->divergence.has_value());
            CHECK(replayed->final_hash == recording.hashes.back());
        }
        const std::vector<std::uint64_t> without_input = hash_stream(spec, ticks, 1);
        CHECK(without_input.back() != recording.hashes.back());
    }
}

TEST_CASE("the pointer hook queues an edit only when the pointer state changes") {
    constexpr std::uint32_t agents = 1500;
    SceneState state = strata::sim::make_scene_state(spec_for(1, agents, scripted_off), nullptr);
    const strata::sim::WorldExtent extent = garden::extent_of(*state.simulation);
    strata::studio::ViewportInput input;
    input.hovered = true;
    input.world_x = extent.width * 0.25F;
    input.world_y = extent.height * 0.75F;
    std::vector<strata::sim::ComponentEdit> edits;
    strata::samples_ui::map_garden_input(input, state, edits);
    CHECK(edits.empty());

    input.button_down[static_cast<std::size_t>(strata::studio::HookButton::primary)] = true;
    strata::samples_ui::map_garden_input(input, state, edits);
    REQUIRE(edits.size() == 1);
    const garden::PointerCommand pressed = garden::decode_pointer(edits[0].bits, extent);
    CHECK(pressed.attract);
    CHECK_FALSE(pressed.repel);
    CHECK(std::abs(pressed.x - input.world_x) < extent.width / 60000.0F * 2.0F);
    CHECK(std::abs(pressed.y - input.world_y) < extent.height / 60000.0F * 2.0F);

    strata::sim::queue_component_edit(state, edits[0]);
    edits.clear();
    strata::samples_ui::map_garden_input(input, state, edits);
    CHECK(edits.empty());

    input.button_down[static_cast<std::size_t>(strata::studio::HookButton::primary)] = false;
    input.button_down[static_cast<std::size_t>(strata::studio::HookButton::secondary)] = true;
    strata::samples_ui::map_garden_input(input, state, edits);
    REQUIRE(edits.size() == 1);
    CHECK(garden::decode_pointer(edits[0].bits, extent).repel);

    strata::sim::queue_component_edit(state, edits[0]);
    input.button_down[static_cast<std::size_t>(strata::studio::HookButton::secondary)] = false;
    edits.clear();
    strata::samples_ui::map_garden_input(input, state, edits);
    REQUIRE(edits.size() == 1);
    CHECK(edits[0].bits == 0);
}

namespace {

struct EditorSession {
    EditorSession(std::uint32_t agents, std::uint32_t threads)
        : model(log, strata::tests::full_catalog()), hooks{strata::samples_ui::swarm_garden_hooks()} {
        model.measure_ticks = false;
        model.playing = false;
        model.threads = threads;
        model.hooks = std::span<const strata::studio::SceneHooks>(&hooks, 1);
        const std::size_t index = strata::tests::full_catalog().index_of(garden::scene_name).value();
        strata::studio::start_scene(model, index, 7, agents,
                                    strata::sim::default_parameter_values(strata::tests::full_catalog()[index]));
        strata::sim::ensure_simulation(strata::studio::current_scene(model), model.state);
        extent = garden::extent_of(*model.state.simulation);
    }

    void play_tick(std::uint64_t tick) {
        strata::studio::ViewportInput input;
        input.hovered = true;
        const float phase = static_cast<float>(tick) / 80.0F;
        input.world_x = extent.width * (0.25F + 0.5F * phase);
        input.world_y = extent.height * 0.5F;
        const bool attract = tick % 30 < 20;
        const bool repel = tick % 30 >= 20 && tick % 30 < 28;
        input.button_down[static_cast<std::size_t>(strata::studio::HookButton::primary)] = attract;
        input.button_down[static_cast<std::size_t>(strata::studio::HookButton::secondary)] = repel;
        strata::studio::apply_scene_hook_input(model, &input);
        strata::studio::step_tick(model);
        strata::studio::service_monitor(model);
    }

    strata::core::LogBuffer log;
    strata::studio::EditorModel model;
    strata::studio::SceneHooks hooks;
    strata::sim::WorldExtent extent;
};

}

TEST_CASE("a recorded editor session with mouse input replays to the identical hash stream") {
    constexpr std::uint64_t ticks = 80;
    EditorSession session(2000, 4);
    strata::studio::start_recording(session.model);
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        session.play_tick(tick);
    }
    strata::studio::stop_recording(session.model);
    const Recording& recording = session.model.replay.recording_data;
    REQUIRE(recording.tick_count() == ticks);
    std::size_t frames_with_edits = 0;
    for (const InputFrame& frame : recording.frames) {
        frames_with_edits += frame.empty() ? 0U : 1U;
    }
    CHECK(frames_with_edits > 40);
    for (const std::uint32_t threads : {1U, 8U}) {
        INFO("threads " << threads);
        const auto pool = make_pool(threads);
        const auto replayed = strata::sim::replay_recording(strata::tests::full_catalog(), recording, pool.get());
        REQUIRE(replayed.has_value());
        CHECK_FALSE(replayed->divergence.has_value());
        CHECK(replayed->final_hash == recording.hashes.back());
    }
}

TEST_CASE("the determinism shadow world stays in sync with a live pointer, also when it starts late") {
    constexpr std::uint64_t ticks = 70;
    for (const std::uint64_t enable_at : {0ULL, 25ULL}) {
        INFO("shadow enabled at tick " << enable_at);
        EditorSession session(1800, 1);
        for (std::uint64_t tick = 0; tick < ticks; ++tick) {
            if (tick == enable_at) {
                strata::studio::enable_monitor(session.model, 8);
            }
            session.play_tick(tick);
        }
        const strata::studio::MonitorReadout readout =
            strata::studio::monitor_readout(session.model.monitor, session.model.state);
        CHECK(readout.state == strata::studio::MonitorState::in_sync);
        CHECK(readout.shadow_threads == 8);
        CHECK(readout.compared_ticks > 0);
        CHECK(readout.matching_ticks == readout.compared_ticks);
        CHECK_FALSE(session.model.monitor.first_divergence().has_value());
    }
}

namespace {

double median_of(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

std::uint32_t environment_number(const char* name, std::uint32_t fallback) {
    const char* value = std::getenv(name);
    return value == nullptr ? fallback : static_cast<std::uint32_t>(std::strtoul(value, nullptr, 10));
}

}

TEST_CASE("holding an attractor on one spot keeps the tick time stationary", "[stationarity]") {
    const std::uint32_t agents = environment_number("STRATA_GARDEN_AGENTS", 4000);
    const std::uint32_t threads = environment_number("STRATA_GARDEN_THREADS", 1);
    constexpr std::uint64_t early_first = 50;
    constexpr std::uint64_t early_last = 150;
    constexpr std::uint64_t late_first = 500;
    constexpr std::uint64_t late_last = 600;
    constexpr double allowed_factor = 2.0;
    constexpr double dense_factor = 8.0;
    const SceneRunSpec spec = spec_for(1, agents, scripted_off);
    const auto pool = make_pool(threads);
    SceneState state = strata::sim::make_scene_state(spec, pool.get());
    const strata::sim::WorldExtent extent = garden::extent_of(*state.simulation);
    garden::PointerCommand hold;
    hold.x = extent.width * 0.5F;
    hold.y = extent.height * 0.5F;
    hold.attract = true;
    strata::sim::queue_component_edit(state, garden::pointer_edit(garden::encode_pointer(hold, extent)));
    const std::uint32_t cell_count = (static_cast<std::uint32_t>(extent.width / 20.0F) + 1U) *
                                     (static_cast<std::uint32_t>(extent.height / 20.0F) + 1U);
    std::vector<double> early;
    std::vector<double> late;
    std::uint32_t peak_early = 0;
    std::uint32_t peak_late = 0;
    strata::core::Stopwatch watch;
    for (std::uint64_t tick = 1; tick <= late_last; ++tick) {
        watch.restart();
        static_cast<void>(strata::sim::step_scene_tick(garden_scene(), state));
        const double elapsed = watch.elapsed_ms();
        if (tick > early_first && tick <= early_last) {
            early.push_back(elapsed);
            peak_early = std::max(peak_early, garden::peak_cell_population(*state.simulation));
        }
        if (tick > late_first && tick <= late_last) {
            late.push_back(elapsed);
            peak_late = std::max(peak_late, garden::peak_cell_population(*state.simulation));
        }
    }
    const double early_median = median_of(early);
    const double late_median = median_of(late);
    std::fprintf(stderr, "garden held attractor, %u agents: median tick %.3f ms early, %.3f ms late, ratio %.3f; peak cell %u early, %u late\n",
                 agents, early_median, late_median, late_median / early_median, peak_early, peak_late);
    const double mean_occupancy = static_cast<double>(agents) / static_cast<double>(cell_count);
    CHECK(static_cast<double>(peak_early) >= dense_factor * mean_occupancy);
    CHECK(static_cast<double>(peak_late) >= dense_factor * mean_occupancy);
    CHECK(late_median <= early_median * allowed_factor);
}

namespace {

struct ViewCounts {
    std::size_t field = 0;
    std::size_t creatures = 0;
    std::size_t hunters = 0;
    std::size_t oriented = 0;
    std::size_t unit_headings = 0;
};

ViewCounts count_view(const strata::sim::DrawList& list) {
    ViewCounts counts;
    for (std::size_t index = list.static_count; index < list.fixed_count; ++index) {
        const strata::sim::DrawItem& item = list.items[index];
        counts.field += item.layer == strata::sim::DrawLayer::glow && item.shape == strata::sim::ShapeKind::glow ? 1U : 0U;
    }
    for (std::size_t index = list.fixed_count; index < list.items.size(); ++index) {
        const strata::sim::DrawItem& item = list.items[index];
        if (item.entity.is_null() || item.layer != strata::sim::DrawLayer::body) {
            continue;
        }
        const bool hunter = item.shape == strata::sim::ShapeKind::chevron;
        counts.hunters += hunter ? 1U : 0U;
        counts.creatures += hunter ? 0U : 1U;
        if (!strata::sim::is_axis_aligned_square(item)) {
            ++counts.oriented;
        }
        const float ratio = strata::core::math::sqrt(item.axis_x * item.axis_x + item.axis_y * item.axis_y);
        counts.unit_headings += ratio > 0.3F && ratio < 1.0F ? 1U : 0U;
    }
    return counts;
}

const char* polish_directory() {
    return std::getenv("STRATA_POLISH_DIR");
}

}

TEST_CASE("the garden draws shaped creatures up close and a light field from afar") {
    constexpr std::uint32_t agents = 4000;
    SceneState state = strata::sim::make_scene_state(spec_for(1, agents, scripted_on), nullptr);
    for (int tick = 0; tick < 30; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(garden_scene(), state));
    }
    const garden::Summary summary = garden::summarize(*state.simulation);
    const strata::sim::WorldExtent extent = garden::extent_of(*state.simulation);

    strata::sim::DrawList near;
    strata::sim::collect_scene_draw_list(garden_scene(), state,
                                         strata::sim::DrawView{0.0F, 0.0F, extent.width, extent.height, 2.0F}, near);
    const ViewCounts close = count_view(near);
    CHECK(near.static_count > 0);
    CHECK(near.fixed_count == near.static_count);
    CHECK(close.field == 0);
    CHECK(close.creatures == agents - summary.species[garden::predator_species]);
    CHECK(close.hunters == summary.species[garden::predator_species]);
    CHECK(close.oriented == close.creatures + close.hunters);
    CHECK(close.unit_headings == close.oriented);

    strata::sim::DrawList far;
    strata::sim::collect_scene_draw_list(garden_scene(), state,
                                         strata::sim::DrawView{0.0F, 0.0F, extent.width, extent.height, 0.1F}, far);
    const ViewCounts distant = count_view(far);
    CHECK(far.fixed_count > far.static_count);
    CHECK(distant.field > 0);
    CHECK(distant.field < agents / 4);
    CHECK(distant.creatures == 0);
    const auto count_flecks = [](const strata::sim::DrawList& list) {
        std::size_t flecks = 0;
        for (std::size_t index = list.fixed_count; index < list.items.size(); ++index) {
            const strata::sim::DrawItem& item = list.items[index];
            flecks += !item.entity.is_null() && item.layer == strata::sim::DrawLayer::glow ? 1U : 0U;
        }
        return flecks;
    };
    const std::size_t crowded = count_flecks(far);
    CHECK(crowded > agents / 3);
    CHECK(crowded < agents);
    strata::sim::DrawList open;
    strata::sim::collect_scene_draw_list(garden_scene(), state,
                                         strata::sim::DrawView{0.0F, 0.0F, extent.width, extent.height, 0.2F}, open);
    CHECK(count_flecks(open) == agents);
    strata::sim::DrawList repeated;
    strata::sim::collect_scene_draw_list(garden_scene(), state,
                                         strata::sim::DrawView{0.0F, 0.0F, extent.width, extent.height, 0.1F}, repeated);
    CHECK(count_flecks(repeated) == crowded);

    strata::sim::DrawList crossing;
    strata::sim::collect_scene_draw_list(garden_scene(), state,
                                         strata::sim::DrawView{0.0F, 0.0F, extent.width, extent.height, 0.45F}, crossing);
    const ViewCounts between = count_view(crossing);
    CHECK(between.creatures == close.creatures);
    CHECK(count_flecks(crossing) > 0);

    strata::sim::DrawList corner;
    strata::sim::collect_scene_draw_list(
        garden_scene(), state,
        strata::sim::DrawView{0.0F, 0.0F, extent.width * 0.25F, extent.height * 0.25F, 2.0F}, corner);
    CHECK(count_view(corner).creatures < close.creatures / 4);
    CHECK(corner.static_revision == near.static_revision);
    CHECK(far.static_revision != near.static_revision);

    strata::sim::DrawList plain;
    strata::sim::collect_scene_draw_list(garden_scene(), state, plain);
    CHECK(count_view(plain).creatures == close.creatures);
}

TEST_CASE("a zoomed-in garden renders creatures as oriented shapes") {
    const std::uint32_t agents = environment_number("STRATA_GARDEN_ZOOM_AGENTS", 20000);
    const auto pool = make_pool(8);
    SceneState state = strata::sim::make_scene_state(spec_for(1, agents, scripted_on), pool.get());
    for (int tick = 0; tick < 240; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(garden_scene(), state));
    }
    const strata::sim::WorldExtent extent = garden::extent_of(*state.simulation);
    constexpr unsigned width = 1280;
    constexpr unsigned height = 720;
    for (const float scale : {4.0F, 1.2F, 0.45F, 0.32F}) {
        INFO("pixels per unit " << scale);
        const strata::render::Camera camera{extent.width * 0.3F, extent.height * 0.35F, scale};
        strata::render::FrameTarget target(width, height);
        const strata::sim::Color8 background = garden_scene().background;
        REQUIRE(target.clear(strata::render::Rgba{background.r, background.g, background.b, 255}).has_value());
        strata::sim::DrawList list;
        strata::sim::collect_scene_draw_list(garden_scene(), state, strata::render::visible_world(camera, width, height),
                                             list);
        strata::render::SceneRenderer renderer;
        REQUIRE(renderer.draw(target, list, camera, strata::render::SceneDrawOptions{}).has_value());
        const auto image = target.read_back();
        REQUIRE(image.has_value());
        std::size_t lit = 0;
        for (unsigned y = 0; y < height; y += 2) {
            for (unsigned x = 0; x < width; x += 2) {
                const strata::render::Rgba pixel = image->at(x, y);
                lit += pixel.r + pixel.g + pixel.b > 300 ? 1U : 0U;
            }
        }
        CHECK(lit > 500);
        if (const char* directory = polish_directory(); directory != nullptr) {
            const std::string name = "/frame_zoom_" + std::to_string(static_cast<int>(scale * 100.0F)) + ".png";
            REQUIRE(strata::render::write_png(std::string(directory) + name, *image).has_value());
        }
    }
}

TEST_CASE("the garden details section adds a card without moving the default HUD") {
    const char* directory = polish_directory();
    const std::filesystem::path folder = directory != nullptr
                                             ? std::filesystem::path(directory)
                                             : std::filesystem::temp_directory_path() /
                                                   ("strata_garden_hud_" + std::to_string(::getpid()));
    std::filesystem::create_directories(folder);
    strata::studio::SceneHooks with_details = strata::samples_ui::swarm_garden_hooks();
    with_details.default_hud_flags = 1U;
    const auto capture = [&](const strata::studio::SceneHooks& hooks, const std::filesystem::path& out) {
        strata::studio::CaptureOptions options;
        options.catalog = &strata::tests::full_catalog();
        options.hooks = std::span<const strata::studio::SceneHooks>(&hooks, 1);
        options.panel = "viewport";
        options.scene = std::string(garden::scene_name);
        options.tick = 60;
        options.seed = 1;
        options.entities = 4000;
        options.shadow_threads = 2;
        options.out = out.string();
        return strata::studio::capture_ui(options).has_value();
    };
    const std::filesystem::path plain = folder / "ui_default_hud.png";
    const std::filesystem::path detailed = folder / "ui_details.png";
    REQUIRE(capture(strata::samples_ui::swarm_garden_hooks(), plain));
    REQUIRE(capture(with_details, detailed));
    const strata::tests::ImageDifference difference = strata::tests::compare_png_files(detailed, plain, 6);
    REQUIRE(difference.comparable);
    CHECK(difference.differing_pixels > 2000);
    if (directory == nullptr) {
        std::filesystem::remove_all(folder);
    }
}
