#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/net/input_queue.h"
#include "strata/net/rollback_session.h"
#include "strata/net/virtual_network.h"
#include "strata/sim/arena_scene.h"
#include "strata/sim/fixed_step_loop.h"
#include "scene_catalog_fixture.h"

namespace {

using strata::net::NetworkConditions;
using strata::net::RollbackSession;
using strata::net::SessionResult;
using strata::net::SessionSettings;
using strata::net::SessionStatus;

strata::jobs::ThreadPool make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return strata::jobs::ThreadPool(options);
}

SessionSettings arena_settings(std::uint64_t ticks, std::uint32_t latency_ms, std::uint32_t jitter_ms, double loss) {
    SessionSettings settings;
    settings.scene = strata::tests::builtin_catalog().find("arena");
    REQUIRE(settings.scene != nullptr);
    settings.seed = 7;
    settings.ticks = ticks;
    settings.conditions = NetworkConditions{latency_ms, jitter_ms, loss, 1.0};
    return settings;
}

std::unique_ptr<RollbackSession> make_session(const SessionSettings& settings, strata::jobs::ThreadPool* pool) {
    auto session = RollbackSession::create(settings, pool);
    REQUIRE(session.has_value());
    return std::move(*session);
}

SessionResult run_session(const SessionSettings& settings, std::uint32_t threads = 1) {
    strata::jobs::ThreadPool pool = make_pool(threads);
    return make_session(settings, &pool)->run();
}

void require_converged(const SessionResult& result, std::uint64_t ticks) {
    INFO("status " << strata::net::session_status_name(result.status));
    REQUIRE(result.status == SessionStatus::converged);
    CHECK(result.final_ticks[0] == ticks);
    CHECK(result.final_ticks[1] == ticks);
    CHECK(result.final_hashes[0] == result.final_hashes[1]);
    CHECK_FALSE(result.desync.has_value());
    CHECK(result.hash_checks > 0);
    CHECK(result.hash_checks == result.expected_hash_checks);
}

std::uint64_t applied_command(const SessionSettings& settings, std::uint32_t player, std::uint64_t tick) {
    if (tick < settings.input_delay) {
        return settings.initial_commands[player];
    }
    return settings.scene->player_inputs->scripted_command(settings.seed, player, tick, settings.script);
}

std::uint64_t offline_hash(const SessionSettings& settings, bool with_inputs) {
    strata::sim::SceneState state;
    state.seed = settings.seed;
    const auto parameters = settings.scene->player_inputs->session_parameters;
    state.parameters.assign(parameters.begin(), parameters.end());
    strata::sim::ensure_simulation(*settings.scene, state);
    for (std::uint64_t tick = 0; tick < settings.ticks; ++tick) {
        if (with_inputs) {
            const std::array<std::uint64_t, 2> commands = {applied_command(settings, 0, tick),
                                                           applied_command(settings, 1, tick)};
            const strata::sim::InputFrame frame =
                strata::sim::player_input_frame(*settings.scene->player_inputs, tick, commands);
            REQUIRE(state.simulation->apply_input(frame) == 2);
        }
        state.simulation->step();
        ++state.tick;
    }
    return state.simulation->world().state_hash();
}

}

TEST_CASE("the input queue keeps the first confirmed command and predicts the last known one") {
    strata::net::InputQueue queue(5);
    CHECK(queue.frontier() == 0);
    CHECK(queue.predict(3) == 5);
    CHECK(queue.confirm(0, 11));
    CHECK_FALSE(queue.confirm(0, 12));
    CHECK(queue.confirmed(0) == std::optional<std::uint64_t>(11));
    CHECK(queue.confirm(2, 13));
    CHECK(queue.frontier() == 1);
    CHECK(queue.predict(1) == 11);
    CHECK(queue.predict(4) == 13);
    CHECK(queue.confirm(1, 14));
    CHECK(queue.frontier() == 3);
    CHECK(queue.predict(1) == 14);
}

TEST_CASE("the virtual network delivers on its own clock and is reproducible from its seed") {
    const auto deliveries = [](const NetworkConditions& conditions) {
        strata::net::VirtualNetwork network(3, conditions);
        std::vector<std::uint64_t> order;
        std::vector<strata::net::Packet> inbox;
        for (std::uint64_t frame = 0; frame < 400; ++frame) {
            network.advance_to_frame(frame);
            if (frame < 200) {
                strata::net::Packet packet;
                packet.sender = 0;
                packet.sequence = frame;
                network.send(1, packet);
            }
            network.receive(1, inbox);
            for (const strata::net::Packet& packet : inbox) {
                order.push_back(packet.sequence * 1000 + frame);
            }
        }
        return std::make_pair(order, network.stats());
    };
    const auto [instant, instant_stats] = deliveries(NetworkConditions{0, 0, 0.0, 1.0});
    REQUIRE(instant.size() == 200);
    for (std::uint64_t index = 0; index < instant.size(); ++index) {
        CHECK(instant[index] == index * 1000 + index);
    }
    const NetworkConditions noisy{100, 40, 0.2, 1.0};
    const auto first = deliveries(noisy);
    const auto second = deliveries(noisy);
    CHECK(first.first == second.first);
    CHECK(first.second == second.second);
    CHECK(first.second.lost > 0);
    CHECK(first.second.reordered > 0);
    CHECK(first.second.delivered + first.second.lost == 200);
    const auto ordered = deliveries(NetworkConditions{100, 40, 0.0, 0.0});
    CHECK(ordered.second.reordered == 0);
    CHECK(ordered.first.size() == 200);
    const auto silent = deliveries(NetworkConditions{0, 0, 1.0, 1.0});
    CHECK(silent.first.empty());
}

TEST_CASE("a session with zero latency never rolls back") {
    for (const std::uint32_t delay : {0U, 2U}) {
        SessionSettings settings = arena_settings(600, 0, 0, 0.0);
        settings.input_delay = delay;
        const SessionResult result = run_session(settings);
        require_converged(result, 600);
        CHECK(result.rollbacks == 0);
        CHECK(result.stalls == 0);
    }
}

TEST_CASE("a session whose real inputs equal its predictions never rolls back") {
    SessionSettings settings = arena_settings(900, 120, 30, 0.05);
    settings.script = strata::sim::InputScript::steady;
    for (std::uint32_t player = 0; player < 2; ++player) {
        settings.initial_commands[player] =
            settings.scene->player_inputs->scripted_command(settings.seed, player, 0, settings.script);
    }
    const SessionResult result = run_session(settings);
    require_converged(result, 900);
    CHECK(result.rollbacks == 0);
    CHECK(result.final_hashes[0] == offline_hash(settings, true));
}

TEST_CASE("the acceptance configuration converges to the offline result") {
    const SessionSettings settings = arena_settings(3600, 120, 30, 0.05);
    const SessionResult result = run_session(settings);
    require_converged(result, 3600);
    CHECK(result.rollbacks > 0);
    CHECK(result.max_resimulated <= settings.rollback_window);
    CHECK(result.final_hashes[0] == offline_hash(settings, true));
    CHECK(result.final_hashes[0] != offline_hash(settings, false));
}

TEST_CASE("the final state does not depend on the network conditions") {
    const SessionResult quiet = run_session(arena_settings(1200, 0, 0, 0.0));
    const SessionResult noisy = run_session(arena_settings(1200, 200, 60, 0.2));
    require_converged(quiet, 1200);
    require_converged(noisy, 1200);
    CHECK(quiet.final_hashes[0] == noisy.final_hashes[0]);
    CHECK(noisy.rollbacks > 0);
}

TEST_CASE("packet loss up to one half still converges") {
    for (const double loss : {0.1, 0.25, 0.5}) {
        INFO("loss " << loss);
        const SessionResult result = run_session(arena_settings(1200, 80, 20, loss));
        require_converged(result, 1200);
    }
}

TEST_CASE("the same seed gives the same session on repeated runs") {
    const SessionSettings settings = arena_settings(1800, 120, 30, 0.05);
    const SessionResult first = run_session(settings);
    const SessionResult second = run_session(settings);
    require_converged(first, 1800);
    CHECK(first.rollbacks == second.rollbacks);
    CHECK(first.resimulated_ticks == second.resimulated_ticks);
    CHECK(first.max_resimulated == second.max_resimulated);
    CHECK(first.frames == second.frames);
    CHECK(first.peers == second.peers);
    CHECK(first.network == second.network);
    CHECK(first.final_hashes == second.final_hashes);
}

TEST_CASE("the same seed gives the same session at one and eight threads", "[cross_thread]") {
    const SessionSettings settings = arena_settings(1800, 120, 30, 0.05);
    const SessionResult single = run_session(settings, 1);
    const SessionResult eight = run_session(settings, 8);
    require_converged(single, 1800);
    CHECK(single.rollbacks == eight.rollbacks);
    CHECK(single.peers == eight.peers);
    CHECK(single.network == eight.network);
    CHECK(single.final_hashes == eight.final_hashes);
}

TEST_CASE("a corrupted input stream on one peer triggers the desync detector at the first affected tick") {
    SessionSettings settings = arena_settings(600, 60, 10, 0.0);
    settings.hash_interval = 1;
    settings.corruption = strata::net::InputCorruption{1, 200, 0x80};
    const SessionResult result = run_session(settings);
    REQUIRE(result.desync.has_value());
    CHECK(result.desync->tick == 201);
    CHECK(result.desync->local_hash != result.desync->remote_hash);
    CHECK((result.status == SessionStatus::desync_detected || result.status == SessionStatus::hash_mismatch));

    SessionSettings coarse = settings;
    coarse.hash_interval = 30;
    const SessionResult coarse_result = run_session(coarse);
    REQUIRE(coarse_result.desync.has_value());
    CHECK(coarse_result.desync->tick == 210);

    for (const std::uint64_t corrupted : {187ULL, 190ULL, 225ULL, 290ULL, 341ULL}) {
        SessionSettings lossy = arena_settings(600, 120, 30, 0.5);
        lossy.hash_interval = 1;
        lossy.corruption = strata::net::InputCorruption{1, corrupted, 0x80};
        const SessionResult lossy_result = run_session(lossy);
        INFO("corrupted tick " << corrupted << " under loss 0.5");
        REQUIRE(lossy_result.desync.has_value());
        CHECK(lossy_result.desync->tick == corrupted + 1);
        CHECK(lossy_result.hash_checks == lossy_result.expected_hash_checks);
    }
}

TEST_CASE("every checkpoint is compared under heavy loss and no report is held afterwards") {
    for (const std::uint64_t ticks : {600ULL, 3600ULL}) {
        SessionSettings settings = arena_settings(ticks, 120, 30, 0.5);
        settings.hash_interval = 1;
        strata::jobs::ThreadPool pool = make_pool(1);
        std::unique_ptr<RollbackSession> session = make_session(settings, &pool);
        const SessionResult result = session->run();
        INFO("ticks " << ticks);
        require_converged(result, ticks);
        CHECK(result.expected_hash_checks == 2 * (ticks + 1));
        CHECK(result.hash_checks == 2 * (ticks + 1));
        CHECK(session->peer(0).held_hash_reports() == 0);
        CHECK(session->peer(1).held_hash_reports() == 0);
    }
    SessionSettings coarse = arena_settings(605, 120, 30, 0.5);
    coarse.hash_interval = 10;
    const SessionResult coarse_result = run_session(coarse);
    require_converged(coarse_result, 605);
    CHECK(strata::net::checkpoint_count(coarse) == 62);
    CHECK(coarse_result.hash_checks == 124);
}

TEST_CASE("a rollback deeper than the snapshot ring is an explicit error") {
    SessionSettings settings = arena_settings(600, 300, 0, 0.0);
    settings.rollback_window = 4;
    settings.stall_at_window = false;
    const SessionResult result = run_session(settings);
    CHECK(result.status == SessionStatus::rollback_window_exceeded);

    settings.stall_at_window = true;
    const SessionResult stalled = run_session(settings);
    require_converged(stalled, 600);
    CHECK(stalled.stalls > 0);
    CHECK(stalled.max_resimulated <= 4);
}

TEST_CASE("network conditions change while a session runs and the views follow") {
    strata::jobs::ThreadPool pool = make_pool(1);
    const SessionSettings settings = arena_settings(1200, 0, 0, 0.0);
    std::unique_ptr<RollbackSession> session = make_session(settings, &pool);
    for (int frame = 0; frame < 300; ++frame) {
        session->run_frame();
    }
    CHECK(session->view().peers[0].stats.rollbacks == 0);
    const NetworkConditions harsh{150, 40, 0.1, 1.0};
    session->set_conditions(harsh);
    CHECK(session->conditions() == harsh);
    const SessionResult result = session->run();
    require_converged(result, 1200);
    CHECK(result.rollbacks > 0);
    const strata::net::SessionView view = session->view();
    CHECK(view.conditions == harsh);
    CHECK(view.status == SessionStatus::converged);
    CHECK(view.resimulation_history.size() == strata::net::resimulation_history_capacity);
    CHECK(view.resimulation_history.back().frame + 1 == view.frame);
    for (std::uint32_t index = 0; index < 2; ++index) {
        const strata::net::PeerView& peer = view.peers[index];
        CHECK(peer.player == index);
        CHECK(peer.predicted_tick == 1200);
        CHECK(peer.confirmed_tick == 1200);
        REQUIRE(peer.last_confirmed_hash.has_value());
        CHECK(peer.last_confirmed_hash->tick == 1200);
        CHECK(peer.last_confirmed_hash->hash == peer.current_hash);
        CHECK(peer.error == strata::net::PeerError::none);
    }
}

TEST_CASE("manual commands mid-session converge under latency, jitter and loss and change the result") {
    constexpr std::uint64_t ticks = 900;
    const SessionSettings settings = arena_settings(ticks, 120, 30, 0.05);
    const SessionResult scripted = run_session(settings);
    require_converged(scripted, ticks);
    const std::array<std::uint64_t, 4> commands = {
        strata::sim::arena::encode_command(strata::sim::arena::Command{1, 0, 0, false}),
        strata::sim::arena::encode_command(strata::sim::arena::Command{0, -1, 4096, true}),
        strata::sim::arena::encode_command(strata::sim::arena::Command{-1, 1, 20000, true}),
        strata::sim::arena::encode_command(strata::sim::arena::Command{0, 0, 40000, false}),
    };
    constexpr std::uint64_t manual_begin = 150;
    constexpr std::uint64_t manual_end = 450;
    constexpr std::uint64_t manual_segment = 60;
    strata::jobs::ThreadPool pool = make_pool(1);
    std::unique_ptr<RollbackSession> session = make_session(settings, &pool);
    while (!session->finished() && session->frame() < manual_end) {
        if (session->frame() >= manual_begin) {
            const std::size_t segment = static_cast<std::size_t>((session->frame() - manual_begin) / manual_segment);
            session->set_manual_command(0, commands[segment % commands.size()]);
        }
        session->run_frame();
    }
    session->set_manual_command(0, std::nullopt);
    const SessionResult manual = session->run();
    require_converged(manual, ticks);
    CHECK(manual.final_hashes[0] == manual.final_hashes[1]);
    CHECK(manual.final_hashes[0] != scripted.final_hashes[0]);
    CHECK(manual.rollbacks > 0);
}

TEST_CASE("session settings are validated") {
    SessionSettings settings = arena_settings(10, 0, 0, 0.0);
    settings.scene = strata::tests::builtin_catalog().find("particles");
    CHECK_FALSE(strata::net::validate_settings(settings).has_value());
    settings = arena_settings(10, 0, 0, 1.5);
    CHECK_FALSE(strata::net::validate_settings(settings).has_value());
    settings = arena_settings(10, 0, 0, 0.0);
    settings.rollback_window = 0;
    CHECK_FALSE(strata::net::validate_settings(settings).has_value());
    CHECK(strata::net::validate_settings(arena_settings(10, 0, 0, 0.0)).has_value());
}
