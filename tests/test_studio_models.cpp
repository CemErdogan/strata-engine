#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "editor_model.h"
#include "schedule_model.h"
#include "strata/core/log_buffer.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/tick_timing.h"
#include "scene_catalog_fixture.h"
#include "timeline_model.h"

namespace {

using strata::studio::ScheduleConflictView;
using strata::studio::ScheduleView;

const ScheduleConflictView* find_conflict(const ScheduleView& view, const std::string& later, const std::string& earlier) {
    for (const ScheduleConflictView& conflict : view.conflicts) {
        if (view.systems[conflict.later].name == later && view.systems[conflict.earlier].name == earlier) {
            return &conflict;
        }
    }
    return nullptr;
}

strata::jobs::TimingEvent event(std::uint32_t label, std::uint32_t worker, std::uint64_t begin, std::uint64_t end) {
    return strata::jobs::TimingEvent{label, worker, begin, end};
}

}

TEST_CASE("the schedule view of the particles scene names stages, systems and the reasons for each conflict") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("particles");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    state.seed = 1;
    strata::sim::ensure_simulation(*scene, state);
    const ScheduleView view = strata::studio::build_schedule_view(
        state.simulation->scheduler(), state.simulation->world(), &state.simulation->reflection());

    REQUIRE(view.systems.size() == 7);
    REQUIRE(view.stages.size() == 6);
    CHECK(view.stages[0] == std::vector<std::uint32_t>{0, 1});
    CHECK(view.systems[0].name == "spawn");
    CHECK(view.systems[1].name == "apply_forces");
    CHECK(view.systems[1].stage == 0);
    CHECK(view.systems[1].row == 1);
    CHECK(view.systems[2].stage == 1);

    const ScheduleConflictView* integrate = find_conflict(view, "integrate", "apply_forces");
    REQUIRE(integrate != nullptr);
    CHECK(integrate->components == std::vector<std::string>{"Velocity"});
    CHECK(integrate->resources.empty());
    CHECK(integrate->forces_stage);

    const ScheduleConflictView* settle_on_spawn = find_conflict(view, "settle", "spawn");
    REQUIRE(settle_on_spawn != nullptr);
    CHECK(settle_on_spawn->components.empty());
    CHECK(settle_on_spawn->resources == std::vector<std::string>{"ParticleCounters"});
    CHECK_FALSE(settle_on_spawn->forces_stage);

    for (const ScheduleConflictView& conflict : view.conflicts) {
        CHECK(view.systems[conflict.later].stage > view.systems[conflict.earlier].stage);
    }
    CHECK(strata::studio::short_type_name("strata::sim::ParticleCounters") == "ParticleCounters");
    CHECK(strata::studio::short_type_name("Plain") == "Plain");
}

TEST_CASE("a timeline frame is relative to the tick start and nests events by containment") {
    strata::ecs::ScheduleLayout layout;
    layout.stages = {strata::ecs::ScheduleStage{{0, 1}}, strata::ecs::ScheduleStage{{2}}};
    layout.stage_of_system = {0, 0, 1};

    strata::ecs::TickTiming timing;
    timing.tick = 7;
    timing.thread_count = 2;
    timing.valid = true;
    timing.dropped_events = 3;
    timing.lanes.resize(2);
    timing.lanes[0] = {event(2, 0, 1'200, 1'300), event(1, 0, 1'000, 1'400), event(2, 0, 1'250, 1'290),
                       event(3, 0, 1'500, 1'900), event(0, 0, 1'950, 1'960)};
    timing.lanes[1] = {event(2, 1, 1'100, 1'150)};
    timing.stages = {strata::ecs::StageSpan{0, 1'000, 1'400}, strata::ecs::StageSpan{1, 1'500, 1'900}};
    timing.apply_begin_ns = 1'900;
    timing.apply_end_ns = 2'000;

    const strata::studio::TimelineFrame frame = strata::studio::build_timeline_frame(timing, layout);
    CHECK(frame.tick == 7);
    CHECK(frame.thread_count == 2);
    CHECK(frame.dropped_events == 3);
    CHECK(frame.event_count == 6);
    CHECK(frame.total_ns == 1'000);
    REQUIRE(frame.lanes.size() == 2);
    REQUIRE(frame.lanes[0].bars.size() == 5);
    CHECK(frame.lanes[0].bars[0].begin_ns == 0);
    CHECK(frame.lanes[0].bars[0].end_ns == 400);
    CHECK(frame.lanes[0].bars[0].depth == 0);
    CHECK(frame.lanes[0].bars[0].system == 0);
    CHECK(frame.lanes[0].bars[0].stage == 0);
    CHECK(frame.lanes[0].bars[1].depth == 1);
    CHECK(frame.lanes[0].bars[1].system == 1);
    CHECK(frame.lanes[0].bars[2].depth == 2);
    CHECK(frame.lanes[0].bars[3].depth == 0);
    CHECK(frame.lanes[0].bars[3].stage == 1);
    CHECK_FALSE(frame.lanes[0].bars[4].known_system);
    CHECK(frame.lanes[0].depth_count == 3);
    CHECK(frame.lanes[1].depth_count == 1);
    REQUIRE(frame.stages.size() == 2);
    CHECK(frame.stages[1].begin_ns == 500);
    CHECK(frame.apply_begin_ns == 900);
    CHECK(frame.apply_end_ns == 1'000);
}

TEST_CASE("an empty timing produces an empty frame") {
    const strata::studio::TimelineFrame frame =
        strata::studio::build_timeline_frame(strata::ecs::TickTiming{}, strata::ecs::ScheduleLayout{});
    CHECK(frame.total_ns == 0);
    CHECK(frame.lanes.empty());
}

TEST_CASE("ruler steps are one, two or five times a power of ten") {
    CHECK(strata::studio::nice_tick_step_ns(1'000.0, 5) == 200);
    CHECK(strata::studio::nice_tick_step_ns(379'000.0, 6) == 100'000);
    CHECK(strata::studio::nice_tick_step_ns(4'000'000.0, 4) == 1'000'000);
    CHECK(strata::studio::nice_tick_step_ns(80'000.0, 8) == 10'000);
    CHECK(strata::studio::nice_tick_step_ns(0.0, 5) == 1);
}

TEST_CASE("timing capture in the editor model is off unless the panel wants it and follows the thread count") {
    strata::core::LogBuffer log;
    strata::studio::EditorModel model(log, strata::tests::builtin_catalog());
    model.threads = 2;
    const auto scenes = strata::tests::builtin_catalog().scenes();
    std::size_t particles = 0;
    for (std::size_t index = 0; index < scenes.size(); ++index) {
        if (scenes[index].name == "particles") {
            particles = index;
        }
    }
    strata::studio::start_scene(model, particles, 1, 400, strata::sim::default_parameter_values(scenes[particles]));

    for (int tick = 0; tick < 3; ++tick) {
        strata::studio::step_tick(model);
    }
    CHECK(model.timing_history.empty());
    CHECK_FALSE(model.pool->timing_enabled());
    CHECK_FALSE(model.state.simulation->scheduler().timing_capture());

    model.timing_wanted = true;
    for (int tick = 0; tick < 3; ++tick) {
        strata::studio::step_tick(model);
    }
    CHECK(model.pool->timing_enabled());
    REQUIRE(model.timing_history.size() == 3);
    CHECK(model.timing_history.back().thread_count == 2);
    CHECK(model.timing_history.back().lanes.size() == 2);
    CHECK(model.timing_history.back().tick > model.timing_history.front().tick);

    model.timing_wanted = false;
    strata::studio::apply_timing_capture(model);
    CHECK_FALSE(model.pool->timing_enabled());
    CHECK_FALSE(model.state.simulation->scheduler().timing_capture());
    strata::studio::step_tick(model);
    CHECK(model.timing_history.size() == 3);

    model.timing_wanted = true;
    strata::studio::set_threads(model, 1);
    strata::studio::step_tick(model);
    CHECK(model.timing_history.back().lanes.size() == 1);

    strata::studio::restart_scene(model);
    CHECK(model.timing_history.empty());
}

TEST_CASE("the capture history is bounded") {
    strata::core::LogBuffer log;
    strata::studio::EditorModel model(log, strata::tests::builtin_catalog());
    const auto scenes = strata::tests::builtin_catalog().scenes();
    std::size_t particles = 0;
    for (std::size_t index = 0; index < scenes.size(); ++index) {
        if (scenes[index].name == "particles") {
            particles = index;
        }
    }
    strata::studio::start_scene(model, particles, 2, 100, strata::sim::default_parameter_values(scenes[particles]));
    model.timing_wanted = true;
    for (std::size_t tick = 0; tick < strata::studio::timing_history_capacity + 5; ++tick) {
        strata::studio::step_tick(model);
    }
    CHECK(model.timing_history.size() == strata::studio::timing_history_capacity);
}
