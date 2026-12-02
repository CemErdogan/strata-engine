#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <vector>

#include "editor_model.h"
#include "headless_editor.h"
#include "network_model.h"
#include "sample_catalog_fixture.h"
#include "session_view.h"
#include "strata/core/log_buffer.h"
#include "strata/core/math_functions.h"
#include "strata/samples/echo_arena.h"
#include "strata/samples_ui/echo_arena_hooks.h"
#include "strata/samples_ui/scene_hooks.h"

namespace {

namespace echo = strata::samples::echo;
using strata::net::NetworkConditions;
using strata::studio::EditorModel;
using strata::studio::HookKey;
using strata::studio::SessionHudRequests;
using strata::studio::ViewportInput;

constexpr double display_seconds = 1.0 / 120.0 + 1.0e-7;
constexpr float dash_step_per_display_frame = 260.0F / 120.0F;

struct Fixture {
    strata::core::LogBuffer log;
    EditorModel model{log, strata::tests::full_catalog()};

    explicit Fixture(std::uint64_t seed = 1) {
        model.hooks = strata::samples_ui::scene_hooks();
        model.measure_ticks = false;
        model.synthetic_timing = true;
        const std::optional<std::size_t> index = strata::tests::full_catalog().index_of(echo::scene_name);
        REQUIRE(index.has_value());
        strata::studio::start_scene(model, *index, seed, 0, strata::sim::default_parameter_values(strata::tests::full_catalog()[*index]));
        model.network.set_conditions(NetworkConditions{120, 30, 0.05, 1.0});
    }

    void run_frames(std::uint64_t frames) {
        for (std::uint64_t frame = 0; frame < frames; ++frame) {
            strata::studio::step_tick(model);
        }
    }
};

ViewportInput with_keys(std::initializer_list<HookKey> keys) {
    ViewportInput input;
    for (const HookKey key : keys) {
        input.key_down[static_cast<std::size_t>(key)] = true;
    }
    return input;
}

std::size_t items_with_entity(const strata::sim::DrawList& list, strata::ecs::Entity entity) {
    return static_cast<std::size_t>(std::count_if(list.items.begin(), list.items.end(),
                                                  [entity](const strata::sim::DrawItem& item) { return item.entity == entity; }));
}

strata::studio::TwoViewLayout echo_layout() {
    return strata::studio::two_view_layout(strata::sim::WorldExtent{echo::arena_width, echo::arena_height});
}

struct Point {
    float x = 0.0F;
    float y = 0.0F;
};

std::optional<Point> drawn_avatar(const strata::sim::DrawList& list, const strata::studio::TwoViewLayout& layout,
                                  std::uint32_t peer, std::uint32_t player) {
    const strata::ecs::Entity entity = echo::avatar_entity(player);
    for (const strata::sim::DrawItem& item : list.items) {
        const bool in_view = peer == 0 ? item.x < layout.origin_x(1) : item.x >= layout.origin_x(1);
        if (item.entity == entity && in_view) {
            return Point{item.x - layout.origin_x(peer), item.y - layout.origin_y()};
        }
    }
    return std::nullopt;
}

struct FrameRecord {
    std::array<std::array<Point, 2>, 2> drawn{};
    std::array<std::array<Point, 2>, 2> simulated{};
    std::array<bool, 2> rolled{};
    std::array<bool, 2> stalled{};
    std::array<bool, 2> paused{};
    std::array<std::uint32_t, 2> round{};
    std::array<std::array<bool, 2>, 2> dashing{};
    bool stepped = false;
};

std::vector<FrameRecord> record_display_frames(Fixture& fixture, std::uint64_t display_frames) {
    fixture.model.playing = true;
    const strata::studio::TwoViewLayout layout = echo_layout();
    strata::sim::DrawList list;
    std::vector<FrameRecord> records;
    records.reserve(display_frames);
    std::uint64_t last_frame = fixture.model.network.session()->frame();
    for (std::uint64_t display = 0; display < display_frames; ++display) {
        strata::studio::advance_real_time(fixture.model, display_seconds);
        const strata::net::RollbackSession& session = *fixture.model.network.session();
        strata::studio::compose_two_peer_list(fixture.model.network, layout,
                                              strata::studio::interpolation_alpha(fixture.model), list);
        FrameRecord record;
        record.stepped = session.frame() != last_frame;
        last_frame = session.frame();
        for (std::uint32_t peer = 0; peer < 2; ++peer) {
            const strata::net::RollbackPeer& state = session.peer(peer);
            record.rolled[peer] = record.stepped && state.last_frame_resimulated() > 0;
            record.stalled[peer] = record.stepped && state.stalled_last_frame();
            const echo::Summary summary = echo::summarize(*state.scene_state().simulation);
            record.paused[peer] = summary.round_timer > 0;
            record.round[peer] = summary.round;
            for (std::uint32_t player = 0; player < 2; ++player) {
                const std::optional<Point> point = drawn_avatar(list, layout, peer, player);
                REQUIRE(point.has_value());
                record.drawn[peer][player] = *point;
                record.simulated[peer][player] = Point{summary.x[player], summary.y[player]};
                record.dashing[peer][player] = summary.dashing[player];
            }
        }
        records.push_back(record);
    }
    return records;
}

bool near_round_change(const std::vector<FrameRecord>& records, std::size_t index, std::uint32_t peer) {
    for (std::size_t back = 0; back < 4 && back + 1 <= index; ++back) {
        if (records[index - back].round[peer] != records[index - back - 1].round[peer]) {
            return true;
        }
    }
    return false;
}

float distance(Point from, Point to) {
    const float delta_x = to.x - from.x;
    const float delta_y = to.y - from.y;
    return strata::core::math::sqrt(delta_x * delta_x + delta_y * delta_y);
}

}

TEST_CASE("starting the echo arena starts a rollback session on the same scene through the network model") {
    Fixture fixture;
    REQUIRE(fixture.model.network.active());
    CHECK(strata::studio::viewed_scene(fixture.model).name == echo::scene_name);
    CHECK(strata::studio::two_peer_view_active(fixture.model));
    CHECK(fixture.model.network.session()->settings().scene->name == echo::scene_name);
    CHECK(fixture.model.network.session()->settings().seed == 1);
    fixture.run_frames(300);
    const strata::studio::NetworkReadout readout = fixture.model.network.readout();
    CHECK(readout.frame == 300);
    CHECK(readout.rollbacks > 0);
    CHECK_FALSE(readout.desync.has_value());
}

TEST_CASE("other scenes do not start a session and the arena scene keeps its own two-view free path") {
    Fixture fixture;
    const std::optional<std::size_t> particles = strata::tests::full_catalog().index_of("particles");
    REQUIRE(particles.has_value());
    strata::studio::select_scene(fixture.model, *particles);
    CHECK_FALSE(fixture.model.network.active());
    CHECK_FALSE(strata::studio::two_peer_view_active(fixture.model));
    const std::optional<std::size_t> arena = strata::tests::full_catalog().index_of("arena");
    REQUIRE(arena.has_value());
    strata::studio::select_scene(fixture.model, *arena);
    CHECK_FALSE(fixture.model.network.active());
    REQUIRE(strata::studio::start_network_session(fixture.model));
    CHECK(fixture.model.network.session()->settings().scene->name == "arena");
    CHECK_FALSE(strata::studio::two_peer_view_active(fixture.model));
}

TEST_CASE("the HUD sliders and the Network Simulator panel write the same conditions") {
    Fixture fixture;
    fixture.run_frames(30);
    const strata::studio::TwoViewLayout layout = echo_layout();
    SessionHudRequests from_hud;
    from_hud.conditions = NetworkConditions{250, 60, 0.20, 1.0};
    strata::studio::apply_session_requests(fixture.model, from_hud);
    CHECK(fixture.model.network.draft.conditions == *from_hud.conditions);
    CHECK(fixture.model.network.session()->conditions() == *from_hud.conditions);
    CHECK(fixture.model.network.readout().conditions == *from_hud.conditions);
    CHECK(strata::studio::build_session_hud(fixture.model.network, layout).conditions == *from_hud.conditions);

    const NetworkConditions from_panel{40, 5, 0.01, 1.0};
    fixture.model.network.set_conditions(from_panel);
    const strata::studio::SessionHud hud = strata::studio::build_session_hud(fixture.model.network, layout);
    CHECK(hud.conditions == from_panel);
    CHECK(fixture.model.network.draft.conditions == from_panel);
    CHECK(hud.max_latency_ms == strata::studio::slider_max_latency_ms);
    CHECK(hud.max_jitter_ms == strata::studio::slider_max_jitter_ms);
    CHECK(hud.max_loss == strata::studio::slider_max_loss);

    SessionHudRequests clamped;
    clamped.conditions = NetworkConditions{99999, 99999, 7.0, 1.0};
    strata::studio::apply_session_requests(fixture.model, clamped);
    CHECK(fixture.model.network.session()->conditions().latency_ms == strata::net::max_latency_ms);
    CHECK(fixture.model.network.session()->conditions().loss == 1.0);
}

TEST_CASE("the session HUD reads the rollback data the session exposes") {
    Fixture fixture;
    fixture.run_frames(240);
    const strata::studio::TwoViewLayout layout = echo_layout();
    const strata::studio::SessionHud hud = strata::studio::build_session_hud(fixture.model.network, layout);
    const strata::net::SessionView view = fixture.model.network.session()->view();
    CHECK(hud.active);
    CHECK(hud.frame == view.frame);
    CHECK(hud.rollbacks == view.peers[0].stats.rollbacks + view.peers[1].stats.rollbacks);
    CHECK(hud.rollbacks > 0);
    CHECK(hud.max_resimulated >= 1);
    CHECK(hud.peers[0].hash == view.peers[0].current_hash);
    CHECK(hud.peers[1].hash == view.peers[1].current_hash);
    CHECK(hud.peers[0].predicted_tick == view.peers[0].predicted_tick);
    CHECK(hud.strip_count == strata::studio::session_strip_length);
    std::uint32_t strip_total = 0;
    for (std::uint32_t index = 0; index < hud.strip_count; ++index) {
        strip_total += hud.strip[0][index];
    }
    CHECK(strip_total > 0);
    CHECK_FALSE(hud.desync);
    CHECK(hud.peers[0].frames_since_rollback != strata::studio::no_rollback_yet);
    CHECK_FALSE(hud.keyboard_driven[0]);
    CHECK_FALSE(hud.keyboard_driven[1]);
}

TEST_CASE("the viewport draws each peer's own world side by side and leaves a ghost where a guess was wrong") {
    Fixture fixture;
    const strata::studio::TwoViewLayout layout = echo_layout();
    strata::sim::DrawList list;
    bool peers_differed = false;
    bool saw_ghost = false;
    std::size_t first_items = 0;
    for (std::uint64_t frame = 0; frame < 240; ++frame) {
        fixture.model.network.step();
        strata::studio::compose_two_peer_list(fixture.model.network, layout, 1.0F, list);
        const std::size_t count = items_with_entity(list, echo::avatar_entity(0));
        if (frame == 0) {
            first_items = count;
        }
        CHECK(count == first_items);
        const std::optional<Point> left_remote = drawn_avatar(list, layout, 0, 1);
        const std::optional<Point> right_remote = drawn_avatar(list, layout, 1, 1);
        REQUIRE(left_remote.has_value());
        REQUIRE(right_remote.has_value());
        if (left_remote->x != right_remote->x || left_remote->y != right_remote->y) {
            peers_differed = true;
        }
        for (const strata::sim::DrawItem& item : list.items) {
            if (item.entity.is_null() && item.shape == strata::sim::ShapeKind::ring && item.layer == strata::sim::DrawLayer::top &&
                item.color.a > 0 && item.half_size > 12.0F && item.half_size < 20.0F) {
                saw_ghost = true;
            }
        }
    }
    CHECK(first_items > 2);
    CHECK(first_items % 2 == 0);
    CHECK(peers_differed);
    CHECK(saw_ghost);
    for (const strata::sim::DrawItem& item : list.items) {
        CHECK(item.x >= -20.0F);
        CHECK(item.x <= layout.total_width() + 20.0F);
        CHECK(item.y >= -20.0F);
        CHECK(item.y <= layout.total_height());
    }
}

TEST_CASE("on a 120 Hz display the two-peer view moves on every frame in which an avatar moves") {
    Fixture fixture;
    const std::vector<FrameRecord> records = record_display_frames(fixture, 2400);
    std::uint64_t moving = 0;
    std::uint64_t frozen = 0;
    for (std::size_t index = 2; index < records.size(); ++index) {
        const FrameRecord& now = records[index];
        const FrameRecord& before = records[index - 2];
        for (std::uint32_t peer = 0; peer < 2; ++peer) {
            if (now.paused[peer] || before.paused[peer] || now.stalled[peer] || records[index - 1].stalled[peer] ||
                near_round_change(records, index, peer)) {
                continue;
            }
            for (std::uint32_t player = 0; player < 2; ++player) {
                if (distance(before.simulated[peer][player], now.simulated[peer][player]) < 1.0F) {
                    continue;
                }
                ++moving;
                if (distance(records[index - 1].drawn[peer][player], now.drawn[peer][player]) < 1.0e-4F) {
                    ++frozen;
                }
            }
        }
    }
    INFO("moving avatar frames " << moving << ", frames drawn without motion " << frozen);
    CHECK(moving > 1000);
    CHECK(frozen == 0);
}

TEST_CASE("the drawn avatars never jump between display frames except at a round reset") {
    Fixture fixture;
    const std::vector<FrameRecord> records = record_display_frames(fixture, 4800);
    float largest_step = 0.0F;
    float largest_jerk = 0.0F;
    std::uint64_t rollback_frames = 0;
    for (std::size_t index = 2; index < records.size(); ++index) {
        for (std::uint32_t peer = 0; peer < 2; ++peer) {
            rollback_frames += records[index].rolled[peer] ? 1U : 0U;
            if (near_round_change(records, index, peer)) {
                continue;
            }
            for (std::uint32_t player = 0; player < 2; ++player) {
                const float step = distance(records[index - 1].drawn[peer][player], records[index].drawn[peer][player]);
                const float earlier = distance(records[index - 2].drawn[peer][player], records[index - 1].drawn[peer][player]);
                largest_step = std::max(largest_step, step);
                largest_jerk = std::max(largest_jerk, step > earlier ? step - earlier : earlier - step);
            }
        }
    }
    INFO("largest step " << largest_step << " units, largest change of step " << largest_jerk << ", rollback frames "
                         << rollback_frames);
    CHECK(rollback_frames > 50);
    CHECK(largest_step <= dash_step_per_display_frame * 2.75F);
    CHECK(largest_jerk <= dash_step_per_display_frame * 1.25F);
}

TEST_CASE("a rollback correction is spread over several frames instead of one") {
    Fixture fixture;
    const strata::ecs::Entity remote = echo::avatar_entity(1);
    std::uint32_t checked = 0;
    for (std::uint64_t frame = 0; frame < 1800 && checked < 5; ++frame) {
        fixture.model.network.step();
        const strata::studio::PresentedEntity* record = fixture.model.network.presentation(0).find(remote);
        REQUIRE(record != nullptr);
        if (fixture.model.network.session()->peer(0).last_frame_resimulated() == 0 || !record->has_previous) {
            continue;
        }
        const float offset = strata::core::math::sqrt(record->offset_x * record->offset_x + record->offset_y * record->offset_y);
        if (offset < 4.0F) {
            continue;
        }
        const float shown_step = strata::core::math::sqrt((record->shown_x - record->previous_x) * (record->shown_x - record->previous_x) +
                                           (record->shown_y - record->previous_y) * (record->shown_y - record->previous_y));
        CHECK(shown_step < offset);
        CHECK(shown_step <= 260.0F / 60.0F + 1.0F);
        for (int follow = 0; follow < 8; ++follow) {
            fixture.model.network.step();
        }
        const strata::studio::PresentedEntity* later = fixture.model.network.presentation(0).find(remote);
        REQUIRE(later != nullptr);
        const float remaining = strata::core::math::sqrt(later->offset_x * later->offset_x + later->offset_y * later->offset_y);
        CHECK(remaining < offset * 0.5F);
        ++checked;
    }
    CHECK(checked >= 3);
}

TEST_CASE("a held key moves the local avatar within a few session frames") {
    Fixture fixture;
    fixture.run_frames(60);
    const strata::sim::SceneState& local = fixture.model.network.session()->peer(0).scene_state();
    for (int frame = 0; frame < 20; ++frame) {
        const ViewportInput left = with_keys({HookKey::a});
        strata::studio::apply_scene_hook_input(fixture.model, &left);
        strata::studio::step_tick(fixture.model);
    }
    float last_x = echo::summarize(*local.simulation).x[0];
    const ViewportInput left = with_keys({HookKey::a});
    strata::studio::apply_scene_hook_input(fixture.model, &left);
    strata::studio::step_tick(fixture.model);
    REQUIRE(echo::summarize(*local.simulation).x[0] < last_x - 0.5F);
    last_x = echo::summarize(*local.simulation).x[0];
    const float full_step = 100.0F / 60.0F;
    std::uint32_t frames_until_response = 0;
    std::uint32_t frames_until_moving = 0;
    for (std::uint32_t frame = 1; frame <= 30 && frames_until_moving == 0; ++frame) {
        const ViewportInput right = with_keys({HookKey::d});
        strata::studio::apply_scene_hook_input(fixture.model, &right);
        strata::studio::step_tick(fixture.model);
        const float x = echo::summarize(*local.simulation).x[0];
        if (frames_until_response == 0 && x - last_x > -full_step + 0.05F) {
            frames_until_response = frame;
        }
        if (x - last_x > full_step * 0.5F) {
            frames_until_moving = frame;
        }
        last_x = x;
    }
    INFO("frames until the avatar reacted " << frames_until_response << ", until it moved right " << frames_until_moving);
    CHECK(frames_until_response >= 1);
    CHECK(frames_until_response <= 4);
    CHECK(frames_until_moving >= 1);
    CHECK(frames_until_moving <= 10);
    CHECK(strata::studio::build_session_hud(fixture.model.network, echo_layout()).keyboard_driven[0]);
}

TEST_CASE("real key events in the editor reach the session for both players") {
    Fixture fixture;
    fixture.model.playing = false;
    strata::studio::HeadlessEditor editor(fixture.model, 1280, 720);
    REQUIRE(editor.ready());
    editor.set_play_mode(true);
    editor.move_pointer(-50.0F, -50.0F);
    editor.frames(3);
    CHECK_FALSE(fixture.model.network.hook_command().has_value());
    editor.set_key(HookKey::d, true);
    editor.set_key(HookKey::x, true);
    editor.frames(2);
    REQUIRE(fixture.model.network.hook_command().has_value());
    const echo::Command first = echo::decode_command(*fixture.model.network.hook_command());
    CHECK(first.move_x == 1);
    CHECK(first.fire);
    editor.set_key(HookKey::d, false);
    editor.set_key(HookKey::x, false);
    editor.frames(2);
    REQUIRE(fixture.model.network.hook_command().has_value());
    CHECK(echo::decode_command(*fixture.model.network.hook_command()).move_x == 0);
    SessionHudRequests enable;
    enable.second_player_keys = true;
    strata::studio::apply_session_requests(fixture.model, enable);
    editor.set_key(HookKey::k, true);
    editor.frames(2);
    REQUIRE(fixture.model.network.second_hook_command().has_value());
    CHECK(echo::decode_command(*fixture.model.network.second_hook_command()).move_y == 1);
    editor.set_key(HookKey::k, false);
    editor.set_play_mode(false);
    editor.move_pointer(640.0F, 360.0F);
    editor.set_key(HookKey::a, true);
    editor.frames(3);
    CHECK(echo::decode_command(*fixture.model.network.hook_command()).move_x == -1);
    editor.set_key(HookKey::a, false);
    editor.frames(1);
}

TEST_CASE("the first player keeps the script until a key is pressed, then owns the command") {
    using strata::samples_ui::first_player_command;
    const std::uint64_t keep = strata::studio::keep_scripted_command;
    CHECK(first_player_command(ViewportInput{}, keep) == keep);
    const std::uint64_t moving = first_player_command(with_keys({HookKey::d, HookKey::x}), keep);
    REQUIRE(moving != keep);
    const echo::Command command = echo::decode_command(moving);
    CHECK(command.move_x == 1);
    CHECK(command.move_y == 0);
    CHECK(command.fire);
    CHECK_FALSE(command.dash);
    const std::uint64_t released = first_player_command(ViewportInput{}, moving);
    CHECK(released != keep);
    CHECK(echo::decode_command(released).move_x == 0);
    CHECK_FALSE(echo::decode_command(released).fire);
    const echo::Command dashing = echo::decode_command(first_player_command(with_keys({HookKey::up, HookKey::c, HookKey::z}), keep));
    CHECK(dashing.move_y == -1);
    CHECK(dashing.dash);
    CHECK(dashing.lock_on);
    ViewportInput modified = with_keys({HookKey::d});
    modified.modifier_down = true;
    CHECK(first_player_command(modified, keep) == keep);
}

TEST_CASE("the second key set is separate from the first") {
    using strata::samples_ui::first_player_command;
    using strata::samples_ui::second_player_command;
    const std::uint64_t keep = strata::studio::keep_scripted_command;
    CHECK(second_player_command(with_keys({HookKey::d, HookKey::x}), keep) == keep);
    const echo::Command command = echo::decode_command(second_player_command(with_keys({HookKey::l, HookKey::k, HookKey::u, HookKey::o}), keep));
    CHECK(command.move_x == 1);
    CHECK(command.move_y == 1);
    CHECK(command.fire);
    CHECK(command.dash);
    CHECK(first_player_command(with_keys({HookKey::l, HookKey::u}), keep) == keep);
}

TEST_CASE("keys for both players mid-session keep both peers on one hash") {
    Fixture fixture;
    fixture.run_frames(60);
    SessionHudRequests enable;
    enable.second_player_keys = true;
    strata::studio::apply_session_requests(fixture.model, enable);
    for (std::uint64_t frame = 0; frame < 600; ++frame) {
        const ViewportInput input = with_keys(frame % 90 < 45 ? std::initializer_list<HookKey>{HookKey::d, HookKey::x, HookKey::j, HookKey::u}
                                                              : std::initializer_list<HookKey>{HookKey::w, HookKey::c, HookKey::k, HookKey::h});
        strata::studio::apply_scene_hook_input(fixture.model, &input);
        REQUIRE(fixture.model.network.hook_command().has_value());
        REQUIRE(fixture.model.network.second_hook_command().has_value());
        fixture.model.network.step();
    }
    const strata::studio::NetworkReadout readout = fixture.model.network.readout();
    CHECK_FALSE(readout.desync.has_value());
    CHECK(readout.rollbacks > 0);
    fixture.model.network.set_hook_command(std::nullopt);
    fixture.model.network.set_second_hook_command(std::nullopt);
    while (!fixture.model.network.session()->finished() && fixture.model.network.session()->frame() < 700) {
        fixture.model.network.step();
    }
    CHECK_FALSE(fixture.model.network.readout().desync.has_value());
}
