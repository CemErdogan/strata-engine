#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "catch_up.h"
#include "editor_model.h"
#include "scene_catalog_fixture.h"
#include "strata/core/log_buffer.h"
#include "strata/sim/scene_run.h"

namespace {

using strata::studio::CatchUpGovernor;
using strata::studio::EditorModel;

constexpr double frame_budget_ms = 1000.0 / 60.0;
constexpr double step_seconds = 1.0 / 60.0;
constexpr std::uint32_t hard_limit = 8;

struct FakeClock {
    double now = 0.0;
    double cost_per_read = 0.0;
};

double read_fake_clock(void* context) {
    FakeClock* clock = static_cast<FakeClock*>(context);
    const double value = clock->now;
    clock->now += clock->cost_per_read;
    return value;
}

struct Fixture {
    explicit Fixture(double tick_cost_ms) : model(log, strata::tests::builtin_catalog()) {
        clock.cost_per_read = tick_cost_ms;
        model.tick_clock = strata::studio::TickClock{&read_fake_clock, &clock};
        model.measure_ticks = false;
        model.playing = true;
        model.threads = 1;
        const std::size_t index = strata::tests::builtin_catalog().index_of("particles").value();
        strata::studio::start_scene(model, index, 4, 400,
                                    strata::sim::default_parameter_values(strata::tests::builtin_catalog()[index]));
    }

    std::uint64_t frame(double seconds) {
        const std::uint64_t before = model.state.tick;
        strata::studio::advance_real_time(model, seconds);
        return model.state.tick - before;
    }

    strata::core::LogBuffer log;
    EditorModel model;
    FakeClock clock;
};

}

TEST_CASE("the governor allows as many ticks as fit the budget and never fewer than one") {
    CatchUpGovernor governor;
    CHECK(governor.allowed_ticks(frame_budget_ms, hard_limit) == hard_limit);
    CHECK(governor.speed_ratio() == 1.0);
    for (int sample = 0; sample < 8; ++sample) {
        governor.record_tick_cost(5.0);
    }
    CHECK(governor.allowed_ticks(frame_budget_ms, hard_limit) == 3);
    for (int sample = 0; sample < 8; ++sample) {
        governor.record_tick_cost(40.0);
    }
    CHECK(governor.allowed_ticks(frame_budget_ms, hard_limit) == 1);
    for (int sample = 0; sample < 8; ++sample) {
        governor.record_tick_cost(0.5);
    }
    CHECK(governor.allowed_ticks(frame_budget_ms, hard_limit) == hard_limit);
    for (int sample = 0; sample < 8; ++sample) {
        governor.record_tick_cost(1.0e6);
    }
    CHECK(governor.allowed_ticks(frame_budget_ms, hard_limit) == 1);
}

TEST_CASE("one slow tick does not move the cost estimate because it is a median") {
    CatchUpGovernor governor;
    for (int sample = 0; sample < 7; ++sample) {
        governor.record_tick_cost(2.0);
    }
    governor.record_tick_cost(900.0);
    CHECK(governor.recent_tick_cost_ms() == 2.0);
    CHECK(governor.allowed_ticks(frame_budget_ms, hard_limit) == hard_limit);
}

TEST_CASE("the speed ratio follows the share of dropped time and recovers") {
    CatchUpGovernor governor;
    for (int frame = 0; frame < 40; ++frame) {
        governor.record_frame(step_seconds, 2.0 * step_seconds);
    }
    CHECK(governor.speed_ratio() < 0.4);
    CHECK(governor.speed_ratio() > 0.3);
    CHECK(governor.below_real_time());
    for (int frame = 0; frame < 60; ++frame) {
        governor.record_frame(step_seconds, 0.0);
    }
    CHECK(governor.speed_ratio() > 0.99);
    CHECK_FALSE(governor.below_real_time());
}

TEST_CASE("an overloaded loop runs one tick per frame, discards the rest and reports slow motion") {
    Fixture fixture(40.0);
    CHECK(fixture.frame(0.1) == 6);
    for (int frame = 0; frame < 20; ++frame) {
        CHECK(fixture.frame(0.1) == 1);
        CHECK(fixture.model.accumulator_seconds < step_seconds);
    }
    CHECK(fixture.model.catch_up.below_real_time());
    CHECK(fixture.model.catch_up.speed_ratio() < 0.4);
    CHECK(fixture.model.state.tick == 26);
}

TEST_CASE("a cheap tick still catches up after a hitch, up to the hard limit") {
    Fixture fixture(1.0);
    CHECK(fixture.frame(step_seconds + 1.0e-6) == 1);
    CHECK(fixture.frame(3.0 * step_seconds + 1.0e-6) == 3);
    CHECK(fixture.frame(20.0 * step_seconds) == hard_limit);
    CHECK(fixture.model.accumulator_seconds < step_seconds);
    CHECK(fixture.frame(step_seconds + 1.0e-6) == 1);
    CHECK(fixture.frame(step_seconds + 1.0e-6) == 1);
}

TEST_CASE("the loop leaves slow motion once the ticks get cheap again") {
    Fixture fixture(40.0);
    for (int frame = 0; frame < 12; ++frame) {
        fixture.frame(0.1);
    }
    REQUIRE(fixture.model.catch_up.below_real_time());
    fixture.clock.cost_per_read = 1.0;
    for (int frame = 0; frame < 80; ++frame) {
        fixture.frame(step_seconds + 1.0e-6);
    }
    CHECK_FALSE(fixture.model.catch_up.below_real_time());
    CHECK(fixture.model.catch_up.allowed_ticks(frame_budget_ms, hard_limit) > 1);
}

TEST_CASE("clamping the catch up never changes the state hash of any tick") {
    constexpr std::uint64_t ticks = 60;
    strata::sim::SceneRunSpec spec;
    spec.scene = strata::tests::builtin_catalog().find("particles");
    spec.seed = 4;
    spec.entity_count = 400;
    spec.parameters = strata::sim::default_parameter_values(*spec.scene);
    const std::vector<std::uint64_t> reference = strata::sim::run_hash_stream(spec, ticks, nullptr);
    for (const double cost : {0.2, 9.0, 60.0}) {
        INFO("tick cost " << cost);
        Fixture fixture(cost);
        while (fixture.model.state.tick < ticks) {
            fixture.frame(0.05);
            const std::uint64_t tick = fixture.model.state.tick;
            REQUIRE(tick <= ticks + hard_limit);
            if (tick <= ticks) {
                CHECK(*strata::sim::scene_state_hash(fixture.model.state) == reference[tick]);
            }
        }
    }
}

TEST_CASE("a paused loop neither runs ticks nor counts dropped time") {
    Fixture fixture(40.0);
    fixture.model.playing = false;
    CHECK(fixture.frame(1.0) == 0);
    CHECK(fixture.model.catch_up.speed_ratio() == 1.0);
}
