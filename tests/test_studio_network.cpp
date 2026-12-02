#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "editor_model.h"
#include "network_model.h"
#include "session_view.h"
#include "strata/core/log_buffer.h"
#include "strata/core/math_functions.h"
#include "strata/net/rollback_session.h"
#include "strata/render/interpolation.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/arena_scene.h"
#include "scene_catalog_fixture.h"

namespace {

using strata::net::NetworkConditions;
using strata::studio::EditorModel;
using strata::studio::KeyboardState;
using strata::studio::LocalInput;

struct Fixture {
    strata::core::LogBuffer log;
    EditorModel model{log, strata::tests::builtin_catalog()};

    void configure(const NetworkConditions& conditions, std::uint64_t seed = 1) {
        model.network.draft.seed = seed;
        model.network.draft.conditions = conditions;
    }

    void run_frames(std::uint64_t frames) {
        for (std::uint64_t frame = 0; frame < frames; ++frame) {
            model.network.step();
        }
    }
};

std::optional<std::uint64_t> state_hash_of(const EditorModel& model) {
    return strata::sim::scene_state_hash(model.state);
}

}

TEST_CASE("the readout agrees with the session views and results") {
    Fixture fixture;
    fixture.configure(NetworkConditions{120, 30, 0.05, 1.0}, 3);
    REQUIRE(strata::studio::start_network_session(fixture.model));
    fixture.run_frames(300);

    const strata::net::RollbackSession* session = fixture.model.network.session();
    REQUIRE(session != nullptr);
    const strata::net::SessionView view = session->view();
    const strata::net::SessionResult result = session->result();
    const strata::studio::NetworkReadout readout = fixture.model.network.readout();

    CHECK(readout.active);
    CHECK(readout.frame == view.frame);
    CHECK(readout.frame == 300);
    CHECK(readout.status == view.status);
    CHECK(readout.conditions == view.conditions);
    CHECK(readout.network == view.network);
    CHECK(readout.rollbacks == result.rollbacks);
    CHECK(readout.rollbacks > 0);
    CHECK(readout.resimulated_ticks == result.resimulated_ticks);
    CHECK(readout.max_resimulated == result.max_resimulated);
    CHECK(readout.mean_resimulated == result.mean_resimulated());
    CHECK(readout.stalls == result.stalls);
    for (std::uint32_t index = 0; index < strata::net::session_peer_count; ++index) {
        CHECK(readout.peers[index].confirmed_tick == session->peer(index).confirmed_tick());
        CHECK(readout.peers[index].predicted_tick == session->peer(index).tick());
        CHECK(readout.peers[index].current_hash == session->peer(index).current_hash());
        CHECK(readout.peers[index].stats == session->peer(index).stats());
    }
    CHECK(readout.resimulation_history.size() == 300);
    CHECK(fixture.model.network.rollback_series().size() == 300);
    CHECK(fixture.model.network.rollback_series().back() == static_cast<float>(readout.rollbacks));
    CHECK_FALSE(readout.desync.has_value());
}

TEST_CASE("changing the conditions through the model changes the running session") {
    Fixture fixture;
    fixture.configure(NetworkConditions{0, 0, 0.0, 1.0});
    REQUIRE(strata::studio::start_network_session(fixture.model));
    fixture.run_frames(240);
    CHECK(fixture.model.network.readout().rollbacks == 0);

    const NetworkConditions slow{150, 20, 0.1, 1.0};
    fixture.model.network.set_conditions(slow);
    CHECK(fixture.model.network.session()->conditions() == slow);
    CHECK(fixture.model.network.readout().conditions == slow);
    fixture.run_frames(240);
    CHECK(fixture.model.network.readout().rollbacks > 0);
    CHECK(fixture.model.network.readout().max_resimulated > 0);

    fixture.model.network.set_conditions(NetworkConditions{20000, 20000, 3.0, 2.0});
    const NetworkConditions limited = fixture.model.network.session()->conditions();
    CHECK(limited.latency_ms == strata::net::max_latency_ms);
    CHECK(limited.jitter_ms == strata::net::max_jitter_ms);
    CHECK(limited.loss == 1.0);
    CHECK(limited.reorder == 1.0);
}

TEST_CASE("a corrupted input stream shows the desync state with the first differing tick") {
    Fixture clean;
    clean.configure(NetworkConditions{60, 10, 0.0, 1.0});
    clean.model.network.draft.hash_interval = 1;
    REQUIRE(strata::studio::start_network_session(clean.model));
    clean.run_frames(500);
    CHECK_FALSE(clean.model.network.readout().desync.has_value());

    Fixture corrupted;
    corrupted.configure(NetworkConditions{60, 10, 0.0, 1.0});
    corrupted.model.network.draft.hash_interval = 1;
    corrupted.model.network.draft.corrupt_peer_two = true;
    corrupted.model.network.draft.corrupt_tick = 200;
    REQUIRE(strata::studio::start_network_session(corrupted.model));
    corrupted.run_frames(500);
    const strata::studio::NetworkReadout readout = corrupted.model.network.readout();
    REQUIRE(readout.desync.has_value());
    CHECK(readout.desync->tick == 201);
    CHECK(readout.desync->local_hash != readout.desync->remote_hash);
    CHECK(readout.desync == corrupted.model.network.session()->view().desync);
}

TEST_CASE("a session leaves the editor world and its hash stream untouched") {
    Fixture plain;
    for (int step = 0; step < 60; ++step) {
        strata::studio::step_tick(plain.model);
    }
    REQUIRE(state_hash_of(plain.model).has_value());

    Fixture detour;
    detour.configure(NetworkConditions{100, 20, 0.02, 1.0});
    REQUIRE(strata::studio::start_network_session(detour.model));
    for (int step = 0; step < 90; ++step) {
        strata::studio::step_tick(detour.model);
    }
    CHECK(detour.model.state.tick == 0);
    CHECK(detour.model.network.readout().frame == 90);
    strata::studio::stop_network_session(detour.model);
    CHECK_FALSE(detour.model.network.active());
    for (int step = 0; step < 60; ++step) {
        strata::studio::step_tick(detour.model);
    }
    CHECK(detour.model.state.tick == 60);
    CHECK(state_hash_of(detour.model) == state_hash_of(plain.model));
}

TEST_CASE("an idle network model reads as inactive") {
    Fixture fixture;
    const strata::studio::NetworkReadout readout = fixture.model.network.readout();
    CHECK_FALSE(readout.active);
    CHECK(readout.rollbacks == 0);
    CHECK_FALSE(readout.desync.has_value());
    fixture.model.network.step();
    CHECK(fixture.model.network.rollback_series().empty());
}

TEST_CASE("keyboard keys become an arena command with a held aim") {
    KeyboardState keys;
    keys.right = true;
    keys.up = true;
    keys.fire = true;
    const strata::sim::arena::Command diagonal = strata::studio::command_from_keys(keys, 123);
    CHECK(diagonal.move_x == 1);
    CHECK(diagonal.move_y == -1);
    CHECK(diagonal.fire);
    CHECK(diagonal.aim == 7 * 8192);

    const strata::sim::arena::Command idle = strata::studio::command_from_keys(KeyboardState{}, 4242);
    CHECK(idle.move_x == 0);
    CHECK(idle.move_y == 0);
    CHECK_FALSE(idle.fire);
    CHECK(idle.aim == 4242);

    keys.left = true;
    keys.right = true;
    CHECK(strata::studio::command_from_keys(keys, 0).move_x == 0);
}

TEST_CASE("keyboard input drives player one while both peers stay in sync") {
    Fixture scripted;
    scripted.configure(NetworkConditions{60, 10, 0.02, 1.0});
    REQUIRE(strata::studio::start_network_session(scripted.model));
    scripted.run_frames(240);

    Fixture keyboard;
    keyboard.configure(NetworkConditions{60, 10, 0.02, 1.0});
    keyboard.model.network.draft.input = LocalInput::keyboard;
    REQUIRE(strata::studio::start_network_session(keyboard.model));
    KeyboardState keys;
    keys.right = true;
    keys.fire = true;
    keyboard.model.network.set_keyboard(keys);
    keyboard.run_frames(240);

    const strata::studio::NetworkReadout typed = keyboard.model.network.readout();
    const strata::studio::NetworkReadout automatic = scripted.model.network.readout();
    CHECK_FALSE(typed.desync.has_value());
    CHECK(typed.peers[0].current_hash != automatic.peers[0].current_hash);
    CHECK(typed.peers[0].confirmed_tick > 0);

    for (int frame = 0; frame < 120; ++frame) {
        keyboard.model.network.set_conditions(NetworkConditions{0, 0, 0.0, 1.0});
        keyboard.model.network.step();
    }
    const strata::net::SessionView settled = keyboard.model.network.session()->view();
    CHECK(settled.peers[0].last_confirmed_hash.has_value());
    CHECK_FALSE(settled.desync.has_value());
}

TEST_CASE("the arena session view on a 120 Hz display moves every frame and spreads each correction") {
    Fixture fixture;
    fixture.configure(NetworkConditions{120, 30, 0.05, 1.0});
    REQUIRE(strata::studio::start_network_session(fixture.model));
    fixture.model.network.set_player_entity(&strata::sim::arena::avatar_entity);
    fixture.model.playing = true;
    strata::sim::DrawList list;
    std::array<std::optional<std::array<float, 2>>, 2> last{};
    float largest_step = 0.0F;
    float largest_raw_correction = 0.0F;
    std::uint64_t moving_frames = 0;
    std::uint64_t frozen_frames = 0;
    for (int display = 0; display < 2400; ++display) {
        strata::studio::advance_real_time(fixture.model, 1.0 / 120.0 + 1.0e-7);
        strata::studio::compose_local_peer_list(fixture.model.network, strata::studio::interpolation_alpha(fixture.model), list);
        const strata::net::RollbackSession& session = *fixture.model.network.session();
        for (const strata::studio::RollbackMark& mark : fixture.model.network.marks()) {
            if (mark.peer == 0 && mark.frame + 1 == session.frame()) {
                largest_raw_correction = std::max(largest_raw_correction, mark.correction);
            }
        }
        for (std::uint32_t player = 0; player < 2; ++player) {
            const strata::ecs::Entity entity = strata::sim::arena::avatar_entity(player);
            const auto found = std::find_if(list.items.begin(), list.items.end(),
                                            [entity](const strata::sim::DrawItem& item) { return item.entity == entity; });
            REQUIRE(found != list.items.end());
            const std::array<float, 2> now{found->x, found->y};
            if (last[player]) {
                const float delta_x = now[0] - (*last[player])[0];
                const float delta_y = now[1] - (*last[player])[1];
                const float step = strata::core::math::sqrt(delta_x * delta_x + delta_y * delta_y);
                largest_step = std::max(largest_step, step);
                const strata::studio::PresentedEntity* record = fixture.model.network.presentation(0).find(entity);
                REQUIRE(record != nullptr);
                const bool sim_moving = record->has_step && (record->step_x != 0.0F || record->step_y != 0.0F);
                if (sim_moving && display > 2) {
                    ++moving_frames;
                    frozen_frames += step == 0.0F && !session.peer(0).stalled_last_frame() ? 1U : 0U;
                }
            }
            last[player] = now;
        }
    }
    INFO("largest drawn step " << largest_step << ", largest correction " << largest_raw_correction);
    CHECK(moving_frames > 1000);
    CHECK(frozen_frames == 0);
    CHECK(largest_raw_correction > 10.0F);
    CHECK(largest_step < largest_raw_correction * 0.5F);
}

namespace {

float worst_hull_error(const strata::sim::DrawList& previous, const strata::sim::DrawList& current) {
    strata::render::InterpolationTable table;
    strata::sim::DrawList blended;
    strata::render::interpolate_draw_list(previous, current, 0.5F, table, blended);
    float worst = 0.0F;
    for (std::uint32_t player = 0; player < 2; ++player) {
        const strata::ecs::Entity entity = strata::sim::arena::avatar_entity(player);
        const auto is_hull = [entity](const strata::sim::DrawItem& item) {
            return item.entity == entity && item.layer == strata::sim::DrawLayer::body;
        };
        const auto before = std::find_if(previous.items.begin(), previous.items.end(), is_hull);
        const auto now = std::find_if(current.items.begin(), current.items.end(), is_hull);
        REQUIRE(before != previous.items.end());
        REQUIRE(now != current.items.end());
        const strata::sim::DrawItem& drawn = blended.items[static_cast<std::size_t>(now - current.items.begin())];
        const float delta_x = drawn.x - (before->x + now->x) * 0.5F;
        const float delta_y = drawn.y - (before->y + now->y) * 0.5F;
        worst = std::max(worst, strata::core::math::sqrt(delta_x * delta_x + delta_y * delta_y));
    }
    return worst;
}

void move_projectiles_first(strata::sim::DrawList& list) {
    std::stable_partition(list.items.begin() + static_cast<std::ptrdiff_t>(list.fixed_count), list.items.end(),
                          [](const strata::sim::DrawItem& item) { return item.entity.index >= 2; });
}

}

TEST_CASE("the arena without a session interpolates each avatar hull from its own previous position") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("arena");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    state.seed = 1;
    strata::sim::ensure_simulation(*scene, state);
    strata::sim::DrawList previous;
    strata::sim::collect_scene_draw_list(*scene, state, previous);
    float worst_now = 0.0F;
    float worst_with_projectiles_first = 0.0F;
    for (int tick = 0; tick < 600; ++tick) {
        strata::sim::run_fixed_steps(*scene, state, 1);
        strata::sim::DrawList current;
        strata::sim::collect_scene_draw_list(*scene, state, current);
        worst_now = std::max(worst_now, worst_hull_error(previous, current));
        strata::sim::DrawList old_previous = previous;
        strata::sim::DrawList old_current = current;
        move_projectiles_first(old_previous);
        move_projectiles_first(old_current);
        worst_with_projectiles_first = std::max(worst_with_projectiles_first, worst_hull_error(old_previous, old_current));
        previous = current;
    }
    INFO("worst hull error " << worst_now << ", with projectiles listed first " << worst_with_projectiles_first);
    CHECK(worst_now < 0.01F);
    CHECK(worst_with_projectiles_first > 2.0F);
}
