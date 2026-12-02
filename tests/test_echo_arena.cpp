#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "sample_catalog_fixture.h"
#include "strata/core/math_functions.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/net/rollback_session.h"
#include "strata/samples/echo_arena.h"
#include "strata/sim/arena_scene.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/scene_run.h"

namespace {

namespace echo = strata::samples::echo;
using strata::net::NetworkConditions;
using strata::net::RollbackSession;
using strata::net::SessionResult;
using strata::net::SessionSettings;
using strata::net::SessionStatus;
using strata::sim::SceneState;

const strata::sim::SceneDefinition& echo_scene() {
    const strata::sim::SceneDefinition* scene = strata::tests::full_catalog().find(echo::scene_name);
    REQUIRE(scene != nullptr);
    return *scene;
}

SceneState make_state(std::uint64_t seed, double autopilot) {
    SceneState state;
    state.seed = seed;
    state.parameters = {autopilot, 220.0};
    strata::sim::ensure_simulation(echo_scene(), state);
    return state;
}

echo::Summary summary_of(const SceneState& state) {
    return echo::summarize(*state.simulation);
}

void drive(SceneState& state, std::uint64_t ticks, std::uint64_t first_command, std::uint64_t second_command) {
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        const std::array<std::uint64_t, 2> commands = {first_command, second_command};
        const strata::sim::InputFrame frame = strata::sim::player_input_frame(echo::input_binding, state.tick, commands);
        state.simulation->apply_input(frame);
        state.simulation->step();
        ++state.tick;
    }
}

strata::jobs::ThreadPool make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return strata::jobs::ThreadPool(options);
}

SessionSettings echo_settings(std::uint64_t ticks, std::uint32_t latency_ms, std::uint32_t jitter_ms, double loss) {
    SessionSettings settings;
    settings.scene = &echo_scene();
    settings.seed = 7;
    settings.ticks = ticks;
    settings.conditions = NetworkConditions{latency_ms, jitter_ms, loss, 1.0};
    return settings;
}

void require_converged(const SessionResult& result, std::uint64_t ticks) {
    INFO("status " << strata::net::session_status_name(result.status));
    REQUIRE(result.status == SessionStatus::converged);
    CHECK(result.final_ticks[0] == ticks);
    CHECK(result.final_ticks[1] == ticks);
    CHECK(result.final_hashes[0] == result.final_hashes[1]);
    CHECK_FALSE(result.desync.has_value());
    CHECK(result.hash_checks > 0);
}

constexpr std::uint64_t duel_ticks = 3600;

}

TEST_CASE("the command layout extends the arena command and survives a round trip") {
    const echo::Command command{-1, 1, 12345, true, true, true};
    CHECK(echo::decode_command(echo::encode_command(command)) == command);
    const strata::sim::arena::Command arena_command{1, -1, 777, true};
    const echo::Command from_arena = echo::decode_command(strata::sim::arena::encode_command(arena_command));
    CHECK(from_arena.move_x == 1);
    CHECK(from_arena.move_y == -1);
    CHECK(from_arena.aim == 777);
    CHECK(from_arena.fire);
    CHECK_FALSE(from_arena.dash);
    CHECK_FALSE(from_arena.lock_on);
    CHECK(echo::input_binding.player_count == 2);
    CHECK(echo_scene().player_inputs == &echo::input_binding);
}

TEST_CASE("with the autopilot on both players shoot, get hit and score over a minute of play") {
    for (const std::uint64_t seed : {1ULL, 2ULL, 3ULL}) {
        SceneState state = make_state(seed, 1.0);
        strata::sim::run_fixed_steps(echo_scene(), state, duel_ticks);
        const echo::Summary summary = summary_of(state);
        INFO("seed " << seed);
        CHECK(summary.shots_fired[0] > 20);
        CHECK(summary.shots_fired[1] > 20);
        CHECK(summary.hits_taken[0] + summary.hits_taken[1] > 3);
        CHECK(summary.score[0] + summary.score[1] > 0);
        CHECK(summary.round > 1);
    }
}

TEST_CASE("without input and without the autopilot nothing moves and nothing scores") {
    SceneState state = make_state(1, 0.0);
    const echo::Summary before = summary_of(state);
    strata::sim::run_fixed_steps(echo_scene(), state, 300);
    const echo::Summary after = summary_of(state);
    CHECK(after.x == before.x);
    CHECK(after.y == before.y);
    CHECK(after.score[0] == 0);
    CHECK(after.score[1] == 0);
    CHECK(after.projectiles == 0);
}

TEST_CASE("a locked-on stream of shots hurts the target until the round ends and the next round starts clean") {
    SceneState state = make_state(1, 0.0);
    echo::Command firing;
    firing.fire = true;
    firing.lock_on = true;
    const std::uint64_t fire_bits = echo::encode_command(firing);
    echo::Command climbing;
    climbing.move_y = -1;
    drive(state, 40, echo::encode_command(climbing), 0);
    bool round_over = false;
    for (std::uint64_t tick = 0; tick < 1200 && !round_over; ++tick) {
        drive(state, 1, fire_bits, 0);
        round_over = summary_of(state).round_timer > 0;
    }
    REQUIRE(round_over);
    const echo::Summary down = summary_of(state);
    CHECK(down.hurt[1] > 0);
    CHECK(down.hurt[1] <= echo::hurt_flash_ticks);
    CHECK(down.health[1] == 0);
    CHECK(down.health[0] == echo::starting_health);
    CHECK(down.score[0] == 1);
    CHECK(down.score[1] == 0);
    CHECK(down.last_winner == 1);
    drive(state, echo::round_pause_ticks + 2, 0, 0);
    const echo::Summary next = summary_of(state);
    CHECK(next.round == 2);
    CHECK(next.round_timer == 0);
    CHECK(next.round_age < 4);
    CHECK(next.health[0] == echo::starting_health);
    CHECK(next.health[1] == echo::starting_health);
    CHECK(next.score[0] == 1);
    CHECK(next.projectiles == 0);
    CHECK(down.y[0] != echo::arena_height * 0.5F);
    CHECK(next.x[0] == echo::arena_width * 0.14F);
    CHECK(next.y[0] == echo::arena_height * 0.5F);
}

TEST_CASE("a dash makes the dasher immune to shots and then recharges") {
    SceneState state = make_state(1, 0.0);
    echo::Command shooter;
    shooter.fire = true;
    shooter.lock_on = true;
    echo::Command dodger;
    dodger.dash = true;
    dodger.lock_on = true;
    drive(state, 4, echo::encode_command(shooter), echo::encode_command(dodger));
    CHECK_FALSE(summary_of(state).dash_ready[1]);
    CHECK(summary_of(state).health[1] == echo::starting_health);
    drive(state, 200, echo::encode_command(shooter), 0);
    CHECK(summary_of(state).dash_ready[1]);
}

TEST_CASE("an avatar speeds up over a few ticks and slows down the same way") {
    SceneState state = make_state(1, 0.0);
    echo::Command right;
    right.move_x = 1;
    std::vector<float> steps;
    float last = summary_of(state).x[0];
    for (int tick = 0; tick < 12; ++tick) {
        drive(state, 1, echo::encode_command(right), 0);
        steps.push_back(summary_of(state).x[0] - last);
        last = summary_of(state).x[0];
    }
    const float full = 100.0F / 60.0F;
    CHECK(steps[0] > 0.0F);
    CHECK(steps[0] < full * 0.5F);
    CHECK(steps[2] > steps[0]);
    CHECK(steps[7] > full - 1.0e-3F);
    CHECK(steps[7] < full + 1.0e-3F);
    std::vector<float> stopping;
    for (int tick = 0; tick < 8; ++tick) {
        drive(state, 1, 0, 0);
        stopping.push_back(summary_of(state).x[0] - last);
        last = summary_of(state).x[0];
    }
    CHECK(stopping[0] > 0.0F);
    CHECK(stopping[0] < full);
    CHECK(stopping[6] == 0.0F);
}

TEST_CASE("the aim turns towards a new direction at a bounded rate") {
    SceneState state = make_state(1, 0.0);
    echo::Command behind;
    behind.aim = 32768;
    drive(state, 1, echo::encode_command(behind), 0);
    const echo::Summary first = summary_of(state);
    const float turned = strata::core::math::acos(std::clamp(first.aim_x[0], -1.0F, 1.0F));
    CHECK(turned > 0.25F);
    CHECK(turned < 0.35F);
    drive(state, 12, echo::encode_command(behind), 0);
    CHECK(summary_of(state).aim_x[0] < -0.999F);
}

TEST_CASE("the script holds a command for a whole segment and presses dash only at its start") {
    for (const std::uint64_t seed : {1ULL, 2ULL, 9ULL}) {
        for (std::uint32_t player = 0; player < echo::player_count; ++player) {
            std::uint32_t dashes = 0;
            for (std::uint64_t tick = 0; tick < 2400; ++tick) {
                const echo::Command command = echo::decode_command(echo::scripted_command(seed, player, tick, strata::sim::InputScript::varied));
                const echo::Command segment_start = echo::decode_command(
                    echo::scripted_command(seed, player, tick - tick % echo::script_segment_ticks, strata::sim::InputScript::varied));
                CHECK(command.move_x == segment_start.move_x);
                CHECK(command.move_y == segment_start.move_y);
                CHECK(command.fire == segment_start.fire);
                CHECK(command.lock_on == segment_start.lock_on);
                if (command.dash) {
                    CHECK(tick % echo::script_segment_ticks < 3);
                    ++dashes;
                }
            }
            CHECK(dashes > 0);
        }
    }
}

TEST_CASE("the duel plays the same at every thread count") {
    const strata::sim::SceneRunSpec spec{&echo_scene(), 5, 0, {}};
    std::vector<std::uint64_t> reference;
    for (const std::uint32_t threads : {1U, 2U, 8U}) {
        strata::jobs::ThreadPool pool = make_pool(threads);
        const std::vector<std::uint64_t> stream = strata::sim::run_hash_stream(spec, 900, &pool);
        if (reference.empty()) {
            reference = stream;
        }
        CHECK(stream == reference);
    }
}

TEST_CASE("the acceptance session converges with rollbacks and without desync") {
    const SessionSettings settings = echo_settings(duel_ticks, 120, 30, 0.05);
    strata::jobs::ThreadPool pool = make_pool(1);
    auto created = RollbackSession::create(settings, &pool);
    REQUIRE(created.has_value());
    const SessionResult result = (*created)->run();
    require_converged(result, duel_ticks);
    CHECK(result.rollbacks > 0);
    CHECK(result.max_resimulated <= settings.rollback_window);
}

TEST_CASE("manual commands for both players mid-session converge and change the result") {
    constexpr std::uint64_t ticks = 900;
    const SessionSettings settings = echo_settings(ticks, 120, 30, 0.05);
    strata::jobs::ThreadPool pool = make_pool(1);
    auto scripted_session = RollbackSession::create(settings, &pool);
    REQUIRE(scripted_session.has_value());
    const SessionResult scripted = (*scripted_session)->run();
    require_converged(scripted, ticks);
    const std::array<std::uint64_t, 4> first_commands = {
        echo::encode_command(echo::Command{1, 0, 0, true, false, false}),
        echo::encode_command(echo::Command{0, -1, 4096, true, true, false}),
        echo::encode_command(echo::Command{-1, 1, 20000, false, false, true}),
        echo::encode_command(echo::Command{0, 0, 40000, true, false, true}),
    };
    const std::array<std::uint64_t, 3> second_commands = {
        echo::encode_command(echo::Command{0, 1, 30000, true, false, false}),
        echo::encode_command(echo::Command{-1, 0, 0, false, true, false}),
        echo::encode_command(echo::Command{1, -1, 50000, true, false, true}),
    };
    auto created = RollbackSession::create(settings, &pool);
    REQUIRE(created.has_value());
    RollbackSession& session = **created;
    constexpr std::uint64_t manual_begin = 120;
    constexpr std::uint64_t manual_end = 480;
    while (!session.finished() && session.frame() < manual_end) {
        if (session.frame() >= manual_begin) {
            const std::size_t segment = static_cast<std::size_t>((session.frame() - manual_begin) / 45);
            session.set_manual_command(0, first_commands[segment % first_commands.size()]);
            session.set_manual_command(1, second_commands[(segment + 1) % second_commands.size()]);
        }
        session.run_frame();
    }
    session.set_manual_command(0, std::nullopt);
    session.set_manual_command(1, std::nullopt);
    const SessionResult manual = session.run();
    require_converged(manual, ticks);
    CHECK(manual.final_hashes[0] != scripted.final_hashes[0]);
    CHECK(manual.rollbacks > 0);
}

TEST_CASE("a corrupted input stream on the echo arena triggers the desync detector") {
    SessionSettings settings = echo_settings(600, 60, 10, 0.0);
    settings.hash_interval = 1;
    settings.corruption = strata::net::InputCorruption{1, 200, 0x80};
    strata::jobs::ThreadPool pool = make_pool(1);
    auto created = RollbackSession::create(settings, &pool);
    REQUIRE(created.has_value());
    const SessionResult result = (*created)->run();
    CHECK(result.status == SessionStatus::desync_detected);
    REQUIRE(result.desync.has_value());
    CHECK(result.desync->local_hash != result.desync->remote_hash);
}

TEST_CASE("a harder network stalls but still converges", "[hard]") {
    constexpr std::uint64_t ticks = 1200;
    const SessionSettings settings = echo_settings(ticks, 250, 60, 0.20);
    strata::jobs::ThreadPool pool = make_pool(1);
    auto created = RollbackSession::create(settings, &pool);
    REQUIRE(created.has_value());
    const SessionResult result = (*created)->run();
    require_converged(result, ticks);
    CHECK(result.rollbacks > 0);
}
