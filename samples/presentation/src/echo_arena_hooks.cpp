#include "strata/samples_ui/echo_arena_hooks.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>

#include "strata/samples/echo_arena.h"
#include "strata/samples_ui/hud_style.h"
#include "strata/samples_ui/palette_tint.h"

namespace strata::samples_ui {
namespace {

constexpr std::uint16_t eighth_turn = 8192;
constexpr float strip_full_scale = 16.0F;
constexpr float header_gap_pixels = 6.0F;
constexpr float header_height_pixels = 24.0F;
constexpr float band_gap_pixels = 10.0F;
constexpr float rollback_chip_frames = 50.0F;

constexpr studio::HudColor text_tint = palette_text;
constexpr studio::HudColor muted_tint = palette_muted_text;
constexpr studio::HudColor in_sync_tint = hud_tint(sim::palette::accent_two);
constexpr studio::HudColor desync_tint = hud_tint(sim::palette::alert);
constexpr studio::HudColor waiting_tint = hud_tint(sim::palette::accent_one);
constexpr studio::HudColor rollback_tint = hud_tint(sim::palette::alert);
constexpr std::array<studio::HudColor, 2> player_tints = {hud_tint(samples::echo::player_colors[0]),
                                                          hud_tint(samples::echo::player_colors[1])};
constexpr std::array<studio::HudGlyph, 2> player_glyphs = {studio::HudGlyph::square, studio::HudGlyph::circle};
constexpr std::array<const char*, 2> player_names = {"Player 1", "Player 2"};

constexpr studio::HudPaint panel_paint{
    hud_tint(sim::palette::floor),
    hud_tint(sim::palette::structure_dark),
    text_tint,
    text_tint,
    muted_tint,
    0.0F,
    11.0F,
};

constexpr studio::HudPaint bare_paint{
    studio::HudColor{0.0F, 0.0F, 0.0F, 0.0F},
    studio::HudColor{0.0F, 0.0F, 0.0F, 0.0F},
    text_tint,
    text_tint,
    muted_tint,
    0.0F,
    0.0F,
};

constexpr std::array<studio::HookBinding, 8> shortcut_bindings = {{
    studio::HookBinding{"W A S D or arrows", "Player 1 moves"},
    studio::HookBinding{"X", "Player 1 fires"},
    studio::HookBinding{"C", "Player 1 dashes"},
    studio::HookBinding{"Z", "Player 1 locks on"},
    studio::HookBinding{"I J K L", "Player 2 moves (when ticked)"},
    studio::HookBinding{"U", "Player 2 fires"},
    studio::HookBinding{"O", "Player 2 dashes"},
    studio::HookBinding{"H", "Player 2 locks on"},
}};

struct KeySet {
    studio::HookKey left;
    studio::HookKey right;
    studio::HookKey up;
    studio::HookKey down;
    studio::HookKey alt_left;
    studio::HookKey alt_right;
    studio::HookKey alt_up;
    studio::HookKey alt_down;
    studio::HookKey fire;
    studio::HookKey dash;
    studio::HookKey lock;
};

constexpr KeySet first_keys{studio::HookKey::left, studio::HookKey::right, studio::HookKey::up,   studio::HookKey::down,
                            studio::HookKey::a,    studio::HookKey::d,     studio::HookKey::w,    studio::HookKey::s,
                            studio::HookKey::x,    studio::HookKey::c,     studio::HookKey::z};
constexpr KeySet second_keys{studio::HookKey::j, studio::HookKey::l, studio::HookKey::i, studio::HookKey::k,
                             studio::HookKey::j, studio::HookKey::l, studio::HookKey::i, studio::HookKey::k,
                             studio::HookKey::u, studio::HookKey::o, studio::HookKey::h};

std::uint16_t aim_for(std::int8_t move_x, std::int8_t move_y, std::uint16_t fallback) noexcept {
    if (move_x == 0 && move_y == 0) {
        return fallback;
    }
    constexpr std::array<std::uint16_t, 9> table = {
        static_cast<std::uint16_t>(5 * eighth_turn), static_cast<std::uint16_t>(6 * eighth_turn),
        static_cast<std::uint16_t>(7 * eighth_turn), static_cast<std::uint16_t>(4 * eighth_turn),
        0,
        0,
        static_cast<std::uint16_t>(3 * eighth_turn), static_cast<std::uint16_t>(2 * eighth_turn),
        static_cast<std::uint16_t>(1 * eighth_turn)};
    return table[static_cast<std::size_t>((move_y + 1) * 3 + (move_x + 1))];
}

bool held(const studio::ViewportInput& input, studio::HookKey key) noexcept {
    return !input.modifier_down && input.down(key);
}

std::uint64_t command_from(const studio::ViewportInput& input, std::uint64_t previous, const KeySet& keys) {
    const bool left = held(input, keys.left) || held(input, keys.alt_left);
    const bool right = held(input, keys.right) || held(input, keys.alt_right);
    const bool up = held(input, keys.up) || held(input, keys.alt_up);
    const bool down = held(input, keys.down) || held(input, keys.alt_down);
    samples::echo::Command command;
    command.move_x = static_cast<std::int8_t>((right ? 1 : 0) - (left ? 1 : 0));
    command.move_y = static_cast<std::int8_t>((down ? 1 : 0) - (up ? 1 : 0));
    command.fire = held(input, keys.fire);
    command.dash = held(input, keys.dash);
    command.lock_on = held(input, keys.lock);
    const bool any = command.move_x != 0 || command.move_y != 0 || command.fire || command.dash || command.lock_on;
    if (!any && previous == studio::keep_scripted_command) {
        return studio::keep_scripted_command;
    }
    const std::uint16_t previous_aim =
        previous == studio::keep_scripted_command ? std::uint16_t{0} : static_cast<std::uint16_t>((previous >> 16U) & 0xffffU);
    command.aim = aim_for(command.move_x, command.move_y, previous_aim);
    return samples::echo::encode_command(command);
}

studio::ScreenRect screen_rect(const studio::HudContext& context, float left, float top, float right, float bottom) {
    const studio::ScreenPoint low = studio::world_to_screen(context, left, top);
    const studio::ScreenPoint high = studio::world_to_screen(context, right, bottom);
    return studio::ScreenRect{low.x, low.y, high.x - low.x, high.y - low.y};
}

studio::ScreenRect walled_view(const studio::HudContext& context, const studio::SessionHud& session, std::uint32_t peer) {
    const float wall = samples::echo::wall_thickness;
    return screen_rect(context, session.view_x[peer] - wall, session.view_y[peer] - wall,
                       session.view_x[peer] + session.view_width + wall, session.view_y[peer] + session.view_height + wall);
}

studio::ScreenRect view_rect(const studio::HudContext& context, const studio::SessionHud& session, std::uint32_t peer) {
    return screen_rect(context, session.view_x[peer], session.view_y[peer], session.view_x[peer] + session.view_width,
                       session.view_y[peer] + session.view_height);
}

studio::ScreenRect band_above(const studio::HudContext& context, const studio::SessionHud& session) {
    const studio::ScreenRect left = walled_view(context, session, 0);
    const studio::ScreenRect right = walled_view(context, session, 1);
    const float top = studio::world_to_screen(context, 0.0F, 0.0F).y;
    const float bottom = left.y - header_height_pixels - header_gap_pixels * 2.0F;
    return studio::ScreenRect{left.x, top, right.x + right.width - left.x, std::max(0.0F, bottom - top)};
}

studio::ScreenRect band_below(const studio::HudContext& context, const studio::SessionHud& session) {
    const studio::ScreenRect left = walled_view(context, session, 0);
    const studio::ScreenRect right = walled_view(context, session, 1);
    const float top = left.y + left.height + band_gap_pixels;
    const float bottom = context.viewport.y + context.viewport.height;
    return studio::ScreenRect{left.x, top, right.x + right.width - left.x, std::max(0.0F, bottom - top)};
}

studio::ScreenRect column_of(const studio::ScreenRect& band, std::uint32_t column) {
    const float width = (band.width - 2.0F * band_gap_pixels) / 3.0F;
    return studio::ScreenRect{band.x + static_cast<float>(column) * (width + band_gap_pixels), band.y, width, band.height};
}

studio::HudPlacement placed(float pivot_x, float pivot_y, float width, float offset_y = 0.0F) {
    studio::HudPlacement placement;
    placement.pivot_x = pivot_x;
    placement.pivot_y = pivot_y;
    placement.margin = 0.0F;
    placement.offset_y = offset_y;
    placement.width = width;
    return placement;
}

struct SyncLine {
    const char* chip = "";
    studio::HudColor tint;
};

SyncLine sync_line(const studio::SessionHud& session, char* buffer, std::size_t size) {
    if (session.desync) {
        std::snprintf(buffer, size, "Out of sync at tick %llu", static_cast<unsigned long long>(session.desync_tick));
        return SyncLine{buffer, desync_tint};
    }
    if (session.hash_checks == 0) {
        return SyncLine{"Waiting for the first check", waiting_tint};
    }
    std::snprintf(buffer, size, "In sync, %llu checks agree", static_cast<unsigned long long>(session.hash_checks));
    return SyncLine{buffer, in_sync_tint};
}

void draw_title(const studio::ScreenRect& band) {
    if (studio::hud_begin_card(band, "echo_title", placed(0.0F, 1.0F, 0.0F), bare_paint)) {
        studio::hud_headline(bare_paint, "Echo Arena");
    }
    studio::hud_end_card();
}

void draw_score(const studio::HudContext& context, const studio::ScreenRect& band) {
    const samples::echo::Summary summary = samples::echo::summarize(*context.state->simulation);
    if (studio::hud_begin_card(band, "echo_score", placed(0.5F, 1.0F, 0.0F), bare_paint)) {
        char text[64];
        if (summary.round_timer > 0 && summary.last_winner >= 1 && summary.last_winner <= 2) {
            std::snprintf(text, sizeof(text), "%s takes round %u", player_names[summary.last_winner - 1], summary.round);
        } else if (summary.round_timer > 0) {
            std::snprintf(text, sizeof(text), "Round %u is a draw", summary.round);
        } else {
            std::snprintf(text, sizeof(text), "Round %u", summary.round);
        }
        studio::hud_push_font(studio::HudFont::headline);
        for (std::uint32_t player = 0; player < 2; ++player) {
            char score[32];
            std::snprintf(score, sizeof(score), "%s  %u", player_names[player], summary.score[player]);
            studio::hud_chip(bare_paint, score, player_tints[player], studio::HudChip{true, player == 1});
        }
        studio::hud_pop_font();
        studio::hud_caption(bare_paint, text);
    }
    studio::hud_end_card();
}

void draw_sync(const studio::SessionHud& session, const studio::ScreenRect& band) {
    if (studio::hud_begin_card(band, "echo_sync", placed(1.0F, 1.0F, 0.0F), bare_paint)) {
        char chip_text[64];
        const SyncLine line = sync_line(session, chip_text, sizeof(chip_text));
        studio::hud_right_chip(bare_paint, line.chip, line.tint, studio::HudChip{true, false});
        char text[96];
        studio::hud_push_font(studio::HudFont::small);
        std::snprintf(text, sizeof(text), "%llu rollbacks, %.1f ticks on average, at most %llu",
                      static_cast<unsigned long long>(session.rollbacks), session.mean_resimulated,
                      static_cast<unsigned long long>(session.max_resimulated));
        studio::hud_right_text(muted_tint, text);
        studio::hud_pop_font();
    }
    studio::hud_end_card();
}

void draw_view_header(const studio::HudContext& context, const studio::SessionHud& session, std::uint32_t peer) {
    const studio::ScreenRect view = view_rect(context, session, peer);
    const studio::ScreenRect walled = walled_view(context, session, peer);
    const studio::SessionHudPeer& state = session.peers[peer];
    const std::uint32_t local = state.player < 2 ? state.player : peer;
    const studio::ScreenRect header{walled.x, walled.y - header_height_pixels - header_gap_pixels, walled.width,
                                    header_height_pixels};
    char id[32];
    std::snprintf(id, sizeof(id), "echo_header_%u", peer);
    if (studio::hud_begin_card(header, id, placed(0.0F, 1.0F, walled.width), bare_paint)) {
        char label[96];
        std::snprintf(label, sizeof(label), "Machine %u: %s, %s", peer + 1, player_names[local],
                      session.keyboard_driven[local] ? "on your keys" : "autopilot");
        char tick[64];
        const std::uint64_t ahead = state.predicted_tick > state.confirmed_tick ? state.predicted_tick - state.confirmed_tick : 0;
        std::snprintf(tick, sizeof(tick), "tick %llu, %llu predicted", static_cast<unsigned long long>(state.predicted_tick),
                      static_cast<unsigned long long>(ahead));
        studio::hud_push_font(studio::HudFont::small);
        studio::hud_legend_row(bare_paint, player_tints[local], player_glyphs[local], label, tick);
        studio::hud_pop_font();
    }
    studio::hud_end_card();
    if (state.frames_since_rollback == studio::no_rollback_yet ||
        static_cast<float>(state.frames_since_rollback) >= rollback_chip_frames) {
        return;
    }
    const studio::HudColor tint = rollback_tint;
    std::snprintf(id, sizeof(id), "echo_rollback_%u", peer);
    const studio::ScreenRect corner{view.x + 6.0F, view.y + 6.0F, view.width - 12.0F, view.height - 12.0F};
    if (studio::hud_begin_card(corner, id, placed(1.0F, 0.0F, 0.0F), bare_paint)) {
        char text[48];
        std::snprintf(text, sizeof(text), "rolled back %u %s", state.last_depth, state.last_depth == 1 ? "tick" : "ticks");
        studio::hud_push_font(studio::HudFont::small);
        studio::hud_chip(bare_paint, text, tint, studio::HudChip{true, false});
        studio::hud_pop_font();
    }
    studio::hud_end_card();
}

void draw_network_card(const studio::HudContext& context, const studio::SessionHud& session,
                       const studio::ScreenRect& column) {
    if (studio::hud_begin_card(column, "echo_network", placed(0.0F, 0.0F, column.width), panel_paint)) {
        studio::hud_caption(panel_paint, "Network, one way per packet");
        net::NetworkConditions conditions = session.conditions;
        bool changed = studio::hud_slider_u32(panel_paint, "Latency", &conditions.latency_ms, 0, session.max_latency_ms,
                                              "%u ms");
        changed = studio::hud_slider_u32(panel_paint, "Jitter", &conditions.jitter_ms, 0, session.max_jitter_ms, "%u ms") ||
                  changed;
        changed = studio::hud_slider_percent(panel_paint, "Loss", &conditions.loss, session.max_loss) || changed;
        if (changed && context.requests != nullptr) {
            context.requests->conditions = conditions;
        }
    }
    studio::hud_end_card();
}

void draw_controls_card(const studio::HudContext& context, const studio::SessionHud& session,
                        const studio::ScreenRect& column) {
    if (studio::hud_begin_card(column, "echo_controls", placed(0.0F, 0.0F, column.width), panel_paint)) {
        studio::hud_caption(panel_paint, "Keys: move, fire, dash, lock on");
        studio::hud_legend_row(panel_paint, player_tints[0], player_glyphs[0], player_names[0], "WASD  X  C  Z");
        studio::hud_legend_row(panel_paint, player_tints[1], player_glyphs[1], player_names[1], "IJKL  U  O  H");
        bool second = session.second_player_keys;
        if (studio::hud_toggle(panel_paint, "Player 2 on keys too", &second) && context.requests != nullptr) {
            context.requests->second_player_keys = second;
        }
    }
    studio::hud_end_card();
}

void draw_rollback_card(const studio::SessionHud& session, const studio::ScreenRect& column) {
    if (studio::hud_begin_card(column, "echo_rollbacks", placed(0.0F, 0.0F, column.width), panel_paint)) {
        studio::hud_caption(panel_paint, "Ticks replayed per frame, last 1.5 s");
        studio::hud_bars(panel_paint, "Machine 1", session.strip[0].data(), session.strip_count, strip_full_scale,
                         player_tints[session.peers[0].player < 2 ? session.peers[0].player : 0]);
        studio::hud_bars(panel_paint, "Machine 2", session.strip[1].data(), session.strip_count, strip_full_scale,
                         player_tints[session.peers[1].player < 2 ? session.peers[1].player : 1]);
        char text[64];
        std::snprintf(text, sizeof(text), "%llu stalls", static_cast<unsigned long long>(session.stalls));
        studio::hud_push_font(studio::HudFont::small);
        studio::hud_right_text(muted_tint, text);
        studio::hud_pop_font();
    }
    studio::hud_end_card();
}

void draw_idle(const studio::HudContext& context) {
    if (begin_hud_card(context, "echo_idle", HudCardSpec{HudCorner::top_left, 0.0F, 0.0F, 0.0F, true})) {
        hud_headline("Echo Arena");
        hud_caption("One world with the autopilot on both sides, no network.");
        hud_caption("The Network Simulator starts the two-machine session.");
    }
    end_hud_card();
}

}

std::uint64_t first_player_command(const studio::ViewportInput& input, std::uint64_t previous) {
    return command_from(input, previous, first_keys);
}

std::uint64_t second_player_command(const studio::ViewportInput& input, std::uint64_t previous) {
    return command_from(input, previous, second_keys);
}

void draw_echo_hud(const studio::HudContext& context) {
    if (context.session == nullptr || !context.session->active) {
        draw_idle(context);
        return;
    }
    const studio::SessionHud& session = *context.session;
    const studio::ScreenRect above = band_above(context, session);
    draw_title(above);
    draw_score(context, above);
    draw_sync(session, above);
    for (std::uint32_t peer = 0; peer < 2; ++peer) {
        draw_view_header(context, session, peer);
    }
    const studio::ScreenRect below = band_below(context, session);
    draw_network_card(context, session, column_of(below, 0));
    draw_controls_card(context, session, column_of(below, 1));
    draw_rollback_card(session, column_of(below, 2));
}

const studio::SceneHooks& echo_arena_hooks() noexcept {
    static const studio::SceneHooks hooks = [] {
        studio::SceneHooks result;
        result.scene = samples::echo::scene_name;
        result.draw_hud = &draw_echo_hud;
        result.map_player_command = &first_player_command;
        result.hides_camera_readout = true;
        result.starts_session = true;
        result.two_peer_view = true;
        result.player_entity = &samples::echo::avatar_entity;
        result.map_second_player_command = &second_player_command;
        result.bindings = shortcut_bindings;
        result.hides_world_grid = true;
        return result;
    }();
    return hooks;
}

}
