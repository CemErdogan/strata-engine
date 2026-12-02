#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "editor_model.h"
#include "sample_catalog_fixture.h"
#include "strata/core/log_buffer.h"
#include "strata/core/math_functions.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/samples/rubble_towers.h"
#include "strata/samples_ui/rubble_towers_hooks.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/recording.h"
#include "strata/sim/scene_run.h"

namespace {

namespace towers = strata::samples::towers;
using strata::sim::InputFrame;
using strata::sim::Recording;
using strata::sim::SceneRunSpec;
using strata::sim::SceneState;

constexpr double scripted_on = 1.0;
constexpr double scripted_off = 0.0;
constexpr float standing_tolerance = 1.25F;
constexpr std::uint64_t standing_ticks = 600;

std::unique_ptr<strata::jobs::ThreadPool> make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return std::make_unique<strata::jobs::ThreadPool>(options);
}

const strata::sim::SceneDefinition& towers_scene() {
    const strata::sim::SceneDefinition* scene = strata::tests::full_catalog().find(towers::scene_name);
    REQUIRE(scene != nullptr);
    return *scene;
}

SceneRunSpec spec_for(std::uint64_t seed, std::uint32_t blocks, double scripted) {
    SceneRunSpec spec;
    spec.scene = &towers_scene();
    spec.seed = seed;
    spec.entity_count = blocks;
    spec.parameters = {scripted, 70.0, 20.0, 34.0};
    return spec;
}

InputFrame launch_frame(std::uint64_t tick, const strata::sim::WorldExtent& extent, float x, float y, bool lob,
                        std::uint32_t serial) {
    InputFrame frame;
    frame.tick = tick;
    frame.edits.push_back(towers::launch_edit(towers::encode_launch(towers::LaunchCommand{x, y, lob, serial}, extent)));
    return frame;
}

strata::sim::WorldExtent extent_for(const SceneRunSpec& spec) {
    SceneState state = strata::sim::make_scene_state(spec, nullptr);
    return towers::extent_of(*state.simulation);
}

std::vector<InputFrame> two_launch_frames(const SceneRunSpec& spec, std::uint64_t ticks) {
    const strata::sim::WorldExtent extent = extent_for(spec);
    std::vector<InputFrame> frames(static_cast<std::size_t>(ticks));
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        frames[tick].tick = tick;
    }
    frames[40] = launch_frame(40, extent, extent.width * 0.2F, extent.height * 0.7F, false, 1);
    frames[100] = launch_frame(100, extent, extent.width * 0.35F, extent.height * 0.6F, true, 2);
    return frames;
}

std::vector<std::uint64_t> hash_stream(const SceneRunSpec& spec, std::uint64_t ticks, std::uint32_t threads,
                                       std::span<const InputFrame> frames = {}) {
    const auto pool = make_pool(threads);
    return strata::sim::record_scene(spec, ticks, pool.get(), frames).hashes;
}

}

TEST_CASE("the generator builds towers of different width, height and block size from the seed") {
    const towers::TowerLayout first = towers::make_tower_layout(1, towers::default_block_count, towers::TowerParameters{});
    const towers::TowerLayout again = towers::make_tower_layout(1, towers::default_block_count, towers::TowerParameters{});
    const towers::TowerLayout other = towers::make_tower_layout(2, towers::default_block_count, towers::TowerParameters{});
    const towers::TowerPlan& plan = first.plan;
    CHECK(plan.tower_count >= 6);
    CHECK(plan.block_count == towers::default_block_count);
    std::uint32_t total = 0;
    std::set<float> halves;
    std::set<std::uint32_t> columns;
    std::set<float> heights;
    for (std::uint32_t tower = 0; tower < plan.tower_count; ++tower) {
        const towers::TowerInfo& info = plan.towers[tower];
        total += info.blocks;
        halves.insert(info.half);
        columns.insert(info.columns);
        heights.insert(info.height);
        CHECK(info.first_id + info.blocks <= plan.block_count);
        CHECK(info.height <= static_cast<float>(towers::max_layers_limit) * (2.0F * info.half + 0.01F));
    }
    CHECK(total == plan.block_count);
    CHECK(halves.size() >= 2);
    CHECK(columns.size() >= 3);
    CHECK(heights.size() >= 4);
    CHECK(first.physics.bodies.size() == plan.block_count + 3);
    CHECK(strata::sim::physics::dynamic_body_count(first.physics) == plan.block_count);
    std::set<std::uint32_t> ids;
    for (const auto& body : first.physics.bodies) {
        CHECK(ids.insert(body.id.value).second);
    }
    CHECK(again.plan.towers[3].first_x == plan.towers[3].first_x);
    CHECK(again.physics.settings.world_width == first.physics.settings.world_width);
    const bool differs = other.plan.towers[0].columns != plan.towers[0].columns ||
                         other.plan.towers[0].half != plan.towers[0].half ||
                         other.plan.towers[1].blocks != plan.towers[1].blocks;
    CHECK(differs);
}

TEST_CASE("the block count and the layer limit are parameters") {
    towers::TowerParameters parameters;
    parameters.max_layers = 12;
    const towers::TowerLayout small = towers::make_tower_layout(3, 1200, parameters);
    CHECK(small.plan.block_count == 1200);
    for (std::uint32_t tower = 0; tower < small.plan.tower_count; ++tower) {
        const towers::TowerInfo& info = small.plan.towers[tower];
        CHECK(info.height <= 12.0F * (2.0F * info.half + 0.01F) + 0.001F);
    }
    const towers::TowerLayout tiny = towers::make_tower_layout(3, 5, parameters);
    CHECK(tiny.plan.block_count >= 16);
}

TEST_CASE("towers that nobody touches stay within the stated tolerance for 600 ticks") {
    for (const std::uint64_t seed : {1ULL, 2ULL}) {
        INFO("seed " << seed);
        SceneState state = strata::sim::make_scene_state(spec_for(seed, 0, scripted_off), nullptr);
        float largest = 0.0F;
        for (std::uint64_t tick = 0; tick < standing_ticks; ++tick) {
            static_cast<void>(strata::sim::step_scene_tick(towers_scene(), state));
            if (tick % 10 == 9) {
                const towers::Summary summary = towers::summarize(*state.simulation);
                largest = std::max(largest, summary.max_block_displacement);
            }
        }
        const towers::Summary last = towers::summarize(*state.simulation);
        CHECK(largest <= standing_tolerance);
        CHECK(last.blocks == towers::default_block_count);
        CHECK(last.towers_standing == last.towers);
        CHECK(last.blocks_displaced == 0);
        CHECK(last.launched == 0);
        CHECK(last.max_block_speed < 0.1F);
        CHECK(last.bodies == towers::default_block_count);
    }
}

TEST_CASE("a body that leaves the container is removed instead of falling for ever") {
    SceneState state = strata::sim::make_scene_state(spec_for(2, towers::default_block_count, scripted_on), nullptr);
    for (std::uint64_t tick = 0; tick < 600; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(towers_scene(), state));
    }
    const towers::Summary summary = towers::summarize(*state.simulation);
    const towers::TowerPlan* plan = towers::plan_of(*state.simulation);
    REQUIRE(plan != nullptr);
    const strata::sim::WorldExtent extent = towers::extent_of(*state.simulation);
    CHECK(summary.bodies < plan->block_count + summary.launched);
    CHECK(summary.blocks == plan->block_count);
    CHECK(summary.blocks_displaced > 0);
    strata::sim::DrawList list;
    towers_scene().collect_draw_list(*state.simulation, list);
    for (const strata::sim::DrawItem& item : list.items) {
        CHECK(item.x >= -item.half_size - 13.0F);
        CHECK(item.x <= extent.width + item.half_size + 13.0F);
        CHECK(item.y <= extent.height + item.half_size + 13.0F);
    }
}

TEST_CASE("the launch system runs in a stage before the physics gather so new bodies never appear mid solve") {
    SceneState state = strata::sim::make_scene_state(spec_for(1, 600, scripted_on), nullptr);
    const strata::ecs::Scheduler& scheduler = state.simulation->scheduler();
    std::size_t launch = scheduler.system_count();
    std::size_t gather = scheduler.system_count();
    for (std::size_t index = 0; index < scheduler.system_count(); ++index) {
        if (scheduler.system(index).name == "tower_launch") {
            launch = index;
        }
        if (scheduler.system(index).name == "body_gather") {
            gather = index;
        }
    }
    REQUIRE(launch < scheduler.system_count());
    REQUIRE(gather < scheduler.system_count());
    const auto& stage_of = scheduler.layout().stage_of_system;
    CHECK(stage_of[launch] < stage_of[gather]);
}

TEST_CASE("the scripted launches spawn projectiles through commands and count them") {
    SceneState state = strata::sim::make_scene_state(spec_for(1, 800, scripted_on), nullptr);
    const std::size_t before = *strata::sim::scene_entity_count(state);
    for (std::uint64_t tick = 0; tick <= towers::scripted_first_tick; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(towers_scene(), state));
        const std::size_t now = *strata::sim::scene_entity_count(state);
        CHECK(now == before + (tick >= towers::scripted_first_tick ? 1U : 0U));
    }
    const towers::Summary summary = towers::summarize(*state.simulation);
    CHECK(summary.launched == 1);
    CHECK(summary.scripted_launched == 1);
    CHECK(summary.projectiles_alive == 1);
}

TEST_CASE("the launch velocity reaches the aimed point under the scene gravity") {
    const float gravity = 20.0F;
    const float speed = 70.0F;
    for (const bool lob : {false, true}) {
        INFO("lob " << lob);
        const float from_x = 6.0F;
        const float from_y = 60.0F;
        const float to_x = 70.0F;
        const float to_y = 40.0F;
        const towers::Velocity2 velocity = towers::aim_velocity(from_x, from_y, to_x, to_y, speed, gravity, lob);
        CHECK(std::abs(strata::core::math::sqrt(velocity.x * velocity.x + velocity.y * velocity.y) - speed) < 0.01F);
        float x = from_x;
        float y = from_y;
        float vy = velocity.y;
        float closest = 1.0e9F;
        for (int step = 0; step < 1200 && x < to_x + 5.0F; ++step) {
            vy += gravity / 60.0F;
            x += velocity.x / 60.0F;
            y += vy / 60.0F;
            if (std::abs(x - to_x) < 0.6F) {
                closest = std::min(closest, std::abs(y - to_y));
            }
        }
        CHECK(closest < 1.0F);
    }
    const towers::Velocity2 behind = towers::aim_velocity(6.0F, 60.0F, 3.0F, 60.0F, speed, gravity, false);
    CHECK(behind.x < 0.0F);
}

TEST_CASE("scripted launches bring most towers down", "[collapse]") {
    SceneState state = strata::sim::make_scene_state(spec_for(1, 0, scripted_on), nullptr);
    for (std::uint64_t tick = 0; tick < 900; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(towers_scene(), state));
    }
    const towers::Summary summary = towers::summarize(*state.simulation);
    CHECK(summary.launched == 2 * summary.towers);
    CHECK(summary.towers_standing * 3 <= summary.towers);
    CHECK(summary.blocks_displaced * 2 >= summary.blocks);
    CHECK(summary.blocks == towers::default_block_count);
}

TEST_CASE("the hash stream with scripted launches does not depend on the worker count", "[cross_thread]") {
    constexpr std::uint64_t ticks = 300;
    const std::vector<std::uint64_t> reference = hash_stream(spec_for(1, 1500, scripted_on), ticks, 1);
    const std::vector<std::uint64_t> idle = hash_stream(spec_for(1, 1500, scripted_off), ticks, 1);
    CHECK(reference[towers::scripted_first_tick + 2] != idle[towers::scripted_first_tick + 2]);
    for (const std::uint32_t threads : {2U, 8U, 14U}) {
        INFO("threads " << threads);
        CHECK(hash_stream(spec_for(1, 1500, scripted_on), ticks, threads) == reference);
    }
}

TEST_CASE("a recording with live launches replays to the identical hash stream", "[cross_thread]") {
    constexpr std::uint64_t ticks = 220;
    const SceneRunSpec spec = spec_for(3, 1500, scripted_off);
    const std::vector<InputFrame> frames = two_launch_frames(spec, ticks);
    const auto pool = make_pool(4);
    const Recording recording = strata::sim::record_scene(spec, ticks, pool.get(), frames);
    std::size_t frames_with_edits = 0;
    for (const InputFrame& frame : recording.frames) {
        frames_with_edits += frame.edits.empty() ? 0U : 1U;
    }
    CHECK(frames_with_edits == 2);
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("strata_towers_" + std::to_string(::getpid()) + ".rec");
    REQUIRE(strata::sim::save_recording(path.string(), recording).has_value());
    const auto loaded = strata::sim::load_recording(path.string());
    std::filesystem::remove(path);
    REQUIRE(loaded.has_value());
    for (const std::uint32_t threads : {1U, 8U, 14U}) {
        INFO("threads " << threads);
        const auto replay_pool = make_pool(threads);
        const auto replayed = strata::sim::replay_recording(strata::tests::full_catalog(), *loaded, replay_pool.get());
        REQUIRE(replayed.has_value());
        CHECK_FALSE(replayed->divergence.has_value());
        CHECK(replayed->final_hash == recording.hashes.back());
    }
    CHECK(hash_stream(spec, ticks, 1) != recording.hashes);
    SceneState state = strata::sim::make_scene_state(spec, nullptr);
    CHECK(towers::summarize(*state.simulation).launched == 0);
}

TEST_CASE("a launch is limited by the cooldown and by the projectile cap") {
    const SceneRunSpec spec = spec_for(1, 600, scripted_off);
    const strata::sim::WorldExtent extent = extent_for(spec);
    SceneState state = strata::sim::make_scene_state(spec, nullptr);
    std::uint32_t serial = 0;
    for (std::uint64_t tick = 0; tick < 400; ++tick) {
        strata::sim::queue_component_edit(
            state, towers::launch_edit(towers::encode_launch(
                       towers::LaunchCommand{extent.width * 0.4F, extent.height * 0.5F, false, ++serial}, extent)));
        static_cast<void>(strata::sim::step_scene_tick(towers_scene(), state));
        const towers::Summary summary = towers::summarize(*state.simulation);
        CHECK(summary.launched <= tick / towers::launch_cooldown_ticks + 1);
    }
    CHECK(towers::summarize(*state.simulation).launched >= 400 / towers::launch_cooldown_ticks - 1);
    CHECK(towers::summarize(*state.simulation).launched <= towers::projectile_cap);
}

namespace {

void check_restore_and_resimulate(std::uint32_t threads) {
    constexpr std::uint64_t ticks = 130;
    const SceneRunSpec spec = spec_for(5, 1200, scripted_on);
    const std::vector<InputFrame> frames = two_launch_frames(spec, ticks);
    const auto pool = make_pool(threads);
    SceneState state = strata::sim::make_scene_state(spec, pool.get());
    state.snapshots = strata::sim::SnapshotSettings{ticks + 1, strata::ecs::SnapshotMode::dirty, true};
    state.simulation->configure_snapshots(state.snapshots);
    std::vector<std::uint64_t> original{*strata::sim::scene_state_hash(state)};
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        for (const strata::sim::ComponentEdit& edit : frames[tick].edits) {
            strata::sim::queue_component_edit(state, edit);
        }
        static_cast<void>(strata::sim::step_scene_tick(towers_scene(), state));
        original.push_back(*strata::sim::scene_state_hash(state));
    }
    REQUIRE(towers::summarize(*state.simulation).launched >= 4);
    for (const std::uint64_t restore_tick : {10ULL, 38ULL, 99ULL}) {
        INFO("restore tick " << restore_tick);
        REQUIRE(strata::sim::restore_scene_to_tick(state, restore_tick));
        CHECK(*strata::sim::scene_state_hash(state) == original[restore_tick]);
        for (std::uint64_t tick = restore_tick; tick < ticks; ++tick) {
            strata::sim::resimulate_scene_to_tick(towers_scene(), state, tick + 1);
            REQUIRE(*strata::sim::scene_state_hash(state) == original[tick + 1]);
        }
    }
}

}

TEST_CASE("restoring a snapshot from before a projectile existed and resimulating reaches every original hash") {
    check_restore_and_resimulate(1);
}

TEST_CASE("the same restore and resimulation holds at eight threads", "[cross_thread]") {
    check_restore_and_resimulate(8);
}

namespace {

struct Session {
    Session(double scripted, std::uint32_t blocks, std::uint32_t threads)
        : model(log, strata::tests::full_catalog()), hooks{strata::samples_ui::rubble_towers_hooks()} {
        model.measure_ticks = false;
        model.playing = false;
        model.threads = threads;
        model.hooks = std::span<const strata::studio::SceneHooks>(&hooks, 1);
        const std::size_t index = strata::tests::full_catalog().index_of(towers::scene_name).value();
        strata::studio::start_scene(model, index, 9, blocks, {scripted, 70.0, 20.0, 34.0});
        strata::sim::ensure_simulation(strata::studio::current_scene(model), model.state);
        extent = towers::extent_of(*model.state.simulation);
    }

    strata::studio::ViewportInput idle() const {
        strata::studio::ViewportInput input;
        input.hovered = true;
        input.focused = true;
        input.world_x = extent.width * 0.3F;
        input.world_y = extent.height * 0.6F;
        return input;
    }

    void tick(const strata::studio::ViewportInput& input) {
        strata::studio::apply_scene_hook_input(model, &input);
        strata::studio::step_tick(model);
    }

    void tick_idle() { tick(idle()); }

    void tick_with_click(float fraction_x, float fraction_y) {
        strata::studio::ViewportInput input = idle();
        input.world_x = extent.width * fraction_x;
        input.world_y = extent.height * fraction_y;
        input.button_pressed[static_cast<std::size_t>(strata::studio::HookButton::primary)] = true;
        tick(input);
    }

    std::uint64_t hash() const { return *strata::sim::scene_state_hash(model.state); }

    strata::core::LogBuffer log;
    strata::studio::EditorModel model;
    strata::studio::SceneHooks hooks;
    strata::sim::WorldExtent extent;
};

}

TEST_CASE("the scene turns history on by default with a depth that covers a collapse") {
    Session session(scripted_off, 800, 1);
    CHECK(session.model.history.enabled);
    CHECK(session.model.history.capacity == towers::default_history_depth);
    CHECK(towers::default_history_depth >= 300);
    CHECK(session.model.state.snapshots.capacity == towers::default_history_depth);
    CHECK(session.model.state.simulation->snapshots_enabled());
    const std::size_t other = strata::tests::full_catalog().index_of("particles").value();
    strata::studio::select_scene(session.model, other);
    CHECK_FALSE(session.model.history.enabled);
    CHECK(session.model.history.capacity == strata::studio::default_history_capacity);
    strata::studio::select_scene(session.model, strata::tests::full_catalog().index_of(towers::scene_name).value());
    CHECK(session.model.history.enabled);
}

TEST_CASE("a user choice about the history survives a scene change") {
    Session session(scripted_off, 800, 1);
    strata::studio::set_history_enabled(session.model, false);
    strata::studio::select_scene(session.model, strata::tests::full_catalog().index_of("particles").value());
    strata::studio::select_scene(session.model, strata::tests::full_catalog().index_of(towers::scene_name).value());
    CHECK_FALSE(session.model.history.enabled);
}

TEST_CASE("the pointer hook queues a launch only on a click and numbers it") {
    Session session(scripted_off, 800, 1);
    std::vector<strata::sim::ComponentEdit> edits;
    strata::samples_ui::map_towers_input(session.idle(), session.model.state, edits);
    CHECK(edits.empty());

    strata::studio::ViewportInput click = session.idle();
    click.button_pressed[static_cast<std::size_t>(strata::studio::HookButton::primary)] = true;
    strata::samples_ui::map_towers_input(click, session.model.state, edits);
    REQUIRE(edits.size() == 1);
    const towers::LaunchCommand first = towers::decode_launch(edits[0].bits, session.extent);
    CHECK(first.serial == 1);
    CHECK_FALSE(first.lob);
    CHECK(std::abs(first.x - click.world_x) < session.extent.width / 30000.0F);

    strata::sim::queue_component_edit(session.model.state, edits[0]);
    edits.clear();
    strata::studio::ViewportInput lob = click;
    lob.button_pressed[static_cast<std::size_t>(strata::studio::HookButton::primary)] = false;
    lob.button_pressed[static_cast<std::size_t>(strata::studio::HookButton::secondary)] = true;
    strata::samples_ui::map_towers_input(lob, session.model.state, edits);
    REQUIRE(edits.size() == 1);
    const towers::LaunchCommand second = towers::decode_launch(edits[0].bits, session.extent);
    CHECK(second.serial == 2);
    CHECK(second.lob);
}

TEST_CASE("after a rewind the recorded launches re-run, and a new launch starts a new timeline") {
    constexpr std::uint64_t ticks = 140;
    constexpr std::uint64_t launch_tick = 40;
    Session session(scripted_off, 1200, 1);
    std::vector<std::uint64_t> original{session.hash()};
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        if (tick == launch_tick) {
            session.tick_with_click(0.25F, 0.7F);
        } else {
            session.tick_idle();
        }
        original.push_back(session.hash());
    }
    REQUIRE(session.model.replay.input_log.size() == 1);
    REQUIRE(session.model.replay.high_water == ticks);
    REQUIRE(towers::summarize(*session.model.state.simulation).launched == 1);

    SECTION("an idle pointer after the rewind re-applies the recorded launch and reaches the same hashes") {
        for (const std::uint64_t rewind_tick : {10ULL, 39ULL, 41ULL}) {
            INFO("rewind to " << rewind_tick);
            REQUIRE(strata::studio::rewind_to_tick(session.model, rewind_tick));
            CHECK(session.hash() == original[rewind_tick]);
            while (session.model.state.tick < ticks) {
                session.tick_idle();
                REQUIRE(session.hash() == original[session.model.state.tick]);
            }
            CHECK(session.model.replay.input_log.size() == 1);
            CHECK(session.model.replay.high_water == ticks);
            CHECK(towers::summarize(*session.model.state.simulation).launched == 1);
        }
    }
    SECTION("the existing scrubber step path and the play path re-run the recorded launch as well") {
        REQUIRE(strata::studio::rewind_to_tick(session.model, 20));
        REQUIRE(strata::studio::jump_to_tick(session.model, ticks));
        CHECK(session.hash() == original[ticks]);
        REQUIRE(strata::studio::rewind_to_tick(session.model, 20));
        session.model.playing = true;
        for (int frame = 0; frame < 140 - 20; ++frame) {
            strata::studio::advance_real_time(session.model, 1.0 / 60.0 + 1.0e-6);
        }
        CHECK(session.model.state.tick == ticks);
        CHECK(session.hash() == original[ticks]);
    }
    SECTION("a launch at the rewound tick drops the later history and the old launch never happens") {
        REQUIRE(strata::studio::rewind_to_tick(session.model, 20));
        session.tick_with_click(0.6F, 0.5F);
        CHECK(session.model.replay.input_log.size() == 1);
        CHECK(session.model.replay.input_log.front().tick == 20);
        CHECK(session.model.replay.high_water == 21);
        while (session.model.state.tick < ticks) {
            session.tick_idle();
        }
        CHECK(session.hash() != original[ticks]);
        CHECK(towers::summarize(*session.model.state.simulation).launched == 1);
        CHECK(session.model.replay.input_log.size() == 1);
    }
    SECTION("a launch half way through a re-run keeps the earlier part and discards the rest") {
        REQUIRE(strata::studio::rewind_to_tick(session.model, 30));
        while (session.model.state.tick < 60) {
            session.tick_idle();
        }
        CHECK(session.model.replay.high_water == ticks);
        session.tick_with_click(0.7F, 0.4F);
        CHECK(session.model.replay.high_water == 61);
        REQUIRE(session.model.replay.input_log.size() == 2);
        CHECK(session.model.replay.input_log[0].tick == launch_tick);
        CHECK(session.model.replay.input_log[1].tick == 60);
    }
}

TEST_CASE("the history keys scrub, rewind and resume through the existing editor actions") {
    Session session(scripted_off, 800, 1);
    for (int tick = 0; tick < 200; ++tick) {
        session.tick_idle();
    }
    session.model.playing = true;
    strata::studio::ViewportInput keys = session.idle();
    keys.key_pressed[static_cast<std::size_t>(strata::studio::HookKey::q)] = true;
    keys.modifier_down = true;
    strata::studio::apply_scene_hook_input(session.model, &keys);
    CHECK(session.model.state.tick == 200);
    CHECK(session.model.playing);
    keys.modifier_down = false;
    strata::studio::apply_scene_hook_input(session.model, &keys);
    CHECK(session.model.state.tick == 80);
    CHECK_FALSE(session.model.playing);
    strata::studio::ViewportInput step_forward = session.idle();
    step_forward.key_down[static_cast<std::size_t>(strata::studio::HookKey::right)] = true;
    strata::studio::apply_scene_hook_input(session.model, &step_forward);
    CHECK(session.model.state.tick == 81);
    strata::studio::ViewportInput step_back = session.idle();
    step_back.key_down[static_cast<std::size_t>(strata::studio::HookKey::left)] = true;
    strata::studio::apply_scene_hook_input(session.model, &step_back);
    strata::studio::apply_scene_hook_input(session.model, &step_back);
    CHECK(session.model.state.tick == 79);
    const strata::studio::HudReadout readout = strata::studio::hud_readout_of(session.model);
    CHECK(readout.history.rewound);
    CHECK(readout.history.high_water == 200);
    strata::studio::ViewportInput resume = session.idle();
    resume.key_pressed[static_cast<std::size_t>(strata::studio::HookKey::e)] = true;
    strata::studio::apply_scene_hook_input(session.model, &resume);
    CHECK(session.model.playing);
    for (int frame = 0; frame < 121; ++frame) {
        strata::studio::advance_real_time(session.model, 1.0 / 60.0 + 1.0e-6);
    }
    CHECK(session.model.state.tick == 200);
    CHECK_FALSE(strata::studio::hud_readout_of(session.model).history.rewound);
}

TEST_CASE("a rewind that reaches before the oldest snapshot is refused and the key stays inside the ring") {
    Session session(scripted_off, 600, 1);
    for (int tick = 0; tick < 500; ++tick) {
        session.tick_idle();
    }
    const strata::studio::HistoryReadout history = strata::studio::hud_readout_of(session.model).history;
    CHECK(history.occupancy == towers::default_history_depth);
    CHECK(history.ring_oldest == 500 - towers::default_history_depth + 1);
    strata::studio::ViewportInput keys = session.idle();
    keys.key_pressed[static_cast<std::size_t>(strata::studio::HookKey::q)] = true;
    for (int press = 0; press < 5; ++press) {
        strata::studio::apply_scene_hook_input(session.model, &keys);
    }
    CHECK(session.model.state.tick == history.ring_oldest);
}
