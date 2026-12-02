#include "strata/samples_ui/rubble_towers_hooks.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>

#include "strata/samples/rubble_towers.h"
#include "strata/samples_ui/hud_style.h"
#include "strata/samples_ui/palette_tint.h"

namespace strata::samples_ui {
namespace {

constexpr std::uint32_t details_flag = 1U;
constexpr float summary_card_width = 238.0F;
constexpr float history_card_width = 340.0F;
constexpr float history_stack_offset = 42.0F;
constexpr float details_card_width = 236.0F;
constexpr double ticks_per_second = 60.0;
constexpr double bytes_per_megabyte = 1.0e6;
constexpr std::uint64_t serial_modulus = 0x10000ULL;
constexpr std::size_t timeline_bins = 72;
constexpr std::uint8_t held_bar = 5;
constexpr std::uint8_t head_bar = 18;
constexpr float timeline_full_scale = 18.0F;
constexpr float preview_step_seconds = 1.0F / 60.0F;
constexpr std::uint32_t preview_steps = 600;
constexpr std::uint32_t preview_dash_period = 4;
constexpr studio::HudColor live_tint = hud_tint(sim::palette::accent_two);
constexpr studio::HudColor rewinding_tint = hud_tint(sim::palette::accent_one);
constexpr studio::HudColor idle_tint = palette_muted_text;
constexpr studio::HudColor stone_swatch = hud_tint(sim::palette::structure_light);
constexpr studio::HudColor rubble_swatch = hud_tint(sim::palette::structure_dark);
constexpr studio::HudColor hot_swatch = hud_tint(sim::palette::alert);
constexpr render::Rgba flat_preview = overlay_tint(sim::palette::text);
constexpr render::Rgba lob_preview = overlay_tint(sim::palette::shade(sim::palette::text));

constexpr std::array<studio::HookBinding, 6> bindings = {{
    studio::HookBinding{"Click", "launch"},
    studio::HookBinding{"Right click", "lob"},
    studio::HookBinding{"Left Right", "scrub"},
    studio::HookBinding{"Q", "back 2 s"},
    studio::HookBinding{"E", "re-run"},
    studio::HookBinding{"H", "details"},
}};

void format_count(std::uint64_t value, char* text, std::size_t size) {
    char digits[32];
    const int length = std::snprintf(digits, sizeof(digits), "%llu", static_cast<unsigned long long>(value));
    std::size_t out = 0;
    for (int index = 0; index < length && out + 2 < size; ++index) {
        if (index > 0 && (length - index) % 3 == 0) {
            text[out++] = ',';
        }
        text[out++] = digits[index];
    }
    text[out] = '\0';
}

void draw_summary(const studio::HudContext& context, const samples::towers::Summary& summary) {
    if (begin_hud_card(context, "towers_summary",
                       HudCardSpec{HudCorner::top_left, summary_card_width, 0.0F, 0.0F, true})) {
        hud_headline("Rubble Towers");
        char count[32];
        format_count(summary.blocks, count, sizeof(count));
        char text[96];
        std::snprintf(text, sizeof(text), "%u towers, %s blocks", summary.towers, count);
        hud_caption(text);
        hud_spacer(6.0F);
        std::snprintf(text, sizeof(text), "%u of %u", summary.towers_standing, summary.towers);
        hud_legend_row(stone_swatch, studio::HudGlyph::square, "Standing", text);
        const double rubble =
            summary.blocks == 0 ? 0.0 : 100.0 * static_cast<double>(summary.blocks_displaced) / summary.blocks;
        std::snprintf(text, sizeof(text), "%.0f%%", rubble);
        hud_legend_row(rubble_swatch, studio::HudGlyph::square, "Rubble", text);
        std::snprintf(text, sizeof(text), "%u", summary.launched);
        hud_legend_row(hot_swatch, studio::HudGlyph::circle, "Shots", text);
    }
    end_hud_card();
}

std::array<std::uint8_t, timeline_bins> timeline_of(const studio::HistoryReadout& history) {
    std::array<std::uint8_t, timeline_bins> bins{};
    const double span = static_cast<double>(std::max(history.capacity, 1U));
    const double window_end = static_cast<double>(history.high_water) + 1.0;
    const double window_start = window_end - span;
    const double bin_ticks = span / static_cast<double>(timeline_bins);
    for (std::size_t bin = 0; bin < timeline_bins; ++bin) {
        const double low = window_start + bin_ticks * static_cast<double>(bin);
        const double high = low + bin_ticks;
        const bool held = history.has_ring && high > static_cast<double>(history.ring_oldest) &&
                          low <= static_cast<double>(history.ring_newest);
        bins[bin] = held ? held_bar : 0;
    }
    const double head = (static_cast<double>(history.tick) - window_start) / bin_ticks;
    const auto head_bin = static_cast<std::size_t>(std::clamp(head, 0.0, static_cast<double>(timeline_bins - 1)));
    bins[head_bin] = head_bar;
    return bins;
}

void draw_history(const studio::HudContext& context) {
    const studio::HistoryReadout& history = context.readout.history;
    const HudCardSpec spec{HudCorner::bottom_center, history_card_width, history_stack_offset, 0.0F, true};
    if (begin_hud_card(context, "towers_history", spec)) {
        char text[64];
        if (!history.enabled) {
            hud_chip("History off", idle_tint, studio::HudChip{true, false});
            hud_caption("Turn it on in the Replay Scrubber");
        } else {
            const bool rewound = history.rewound;
            hud_chip(rewound ? "Rewinding" : "Live", rewound ? rewinding_tint : live_tint,
                     studio::HudChip{true, false});
            if (rewound) {
                const double behind = static_cast<double>(history.high_water - std::min(history.tick, history.high_water)) /
                                      ticks_per_second;
                std::snprintf(text, sizeof(text), "%.1f s behind", behind);
            } else {
                std::snprintf(text, sizeof(text), "%.1f of %.0f s kept",
                              static_cast<double>(history.occupancy) / ticks_per_second,
                              static_cast<double>(history.capacity) / ticks_per_second);
            }
            hud_chip(text, idle_tint, studio::HudChip{false, true});
            char tick[32];
            format_count(history.tick, tick, sizeof(tick));
            std::snprintf(text, sizeof(text), "tick %s", tick);
            hud_chip(text, idle_tint, studio::HudChip{false, true});
            const std::array<std::uint8_t, timeline_bins> bins = timeline_of(history);
            hud_bars("History", bins.data(), bins.size(), timeline_full_scale, rewound ? rewinding_tint : live_tint);
        }
    }
    end_hud_card();
}

bool scripted_launches(const sim::SceneState& state) {
    const samples::towers::TowerPlan* plan = samples::towers::plan_of(*state.simulation);
    return plan != nullptr && plan->scripted != 0U;
}

void draw_details(const studio::HudContext& context, const samples::towers::Summary& summary) {
    if (begin_hud_card(context, "towers_details",
                       HudCardSpec{HudCorner::top_right, details_card_width, 0.0F, 0.0F, true})) {
        hud_caption("Details");
        char text[64];
        format_count(context.state->tick, text, sizeof(text));
        hud_small_row("Tick", text);
        if (context.readout.tick_samples > 0) {
            std::snprintf(text, sizeof(text), "%.2f ms, p95 %.2f", context.readout.tick_ms_mean,
                          context.readout.tick_ms_p95);
        } else {
            std::snprintf(text, sizeof(text), "not measured");
        }
        hud_small_row("Tick time", text);
        format_count(summary.blocks_in_motion, text, sizeof(text));
        hud_small_row("Blocks moving", text);
        std::snprintf(text, sizeof(text), "%u of %u", summary.launched, samples::towers::projectile_cap);
        hud_small_row("Shots used", text);
        const studio::HistoryReadout& history = context.readout.history;
        if (history.enabled && history.has_ring) {
            std::snprintf(text, sizeof(text), "%u of %u ticks", history.occupancy, history.capacity);
            hud_small_row("History", text);
            std::snprintf(text, sizeof(text), "%.0f MB", static_cast<double>(history.live_bytes) / bytes_per_megabyte);
            hud_small_row("History memory", text);
        }
        if (context.readout.has_state_hash) {
            std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(context.readout.state_hash));
            hud_small_row("State hash", text);
        }
        hud_small_row("Scripted shots", scripted_launches(*context.state) ? "on" : "off");
    }
    end_hud_card();
}

std::uint32_t map_towers_flags(const studio::ViewportInput& input, std::uint32_t flags) {
    if (input.pressed(studio::HookKey::h)) {
        flags ^= details_flag;
    }
    return flags;
}

void add_preview_arc(const samples::towers::TowerPlan& plan, float gravity, const sim::WorldExtent& extent,
                     float target_x, float target_y, bool lob, render::Rgba color, render::DebugOverlay& overlay) {
    const samples::towers::Velocity2 launch = samples::towers::aim_velocity(
        plan.launcher_x, plan.launcher_y, target_x, target_y, plan.launch_speed, gravity, lob);
    float x = plan.launcher_x;
    float y = plan.launcher_y;
    float velocity_y = launch.y;
    const float direction = target_x >= x ? 1.0F : -1.0F;
    for (std::uint32_t step = 0; step < preview_steps; ++step) {
        velocity_y += gravity * preview_step_seconds;
        const float next_x = x + launch.x * preview_step_seconds;
        const float next_y = y + velocity_y * preview_step_seconds;
        if (step % preview_dash_period < preview_dash_period / 2) {
            overlay.add_line(render::Point2{x, y}, render::Point2{next_x, next_y}, color);
        }
        x = next_x;
        y = next_y;
        if ((next_x - target_x) * direction >= 0.0F || y > plan.ground_top || x < 0.0F || x > extent.width) {
            break;
        }
    }
}

void draw_towers_overlay(const studio::OverlayContext& context, render::DebugOverlay& overlay) {
    if (context.input == nullptr || !context.input->hovered || context.state == nullptr ||
        !context.state->simulation) {
        return;
    }
    const sim::SceneSimulation& simulation = *context.state->simulation;
    const samples::towers::TowerPlan* plan = samples::towers::plan_of(simulation);
    if (plan == nullptr) {
        return;
    }
    const float gravity = samples::towers::parameters_from_values(simulation.config().parameters).gravity;
    const sim::WorldExtent extent = samples::towers::extent_of(simulation);
    const float target_x = context.input->world_x;
    const float target_y = context.input->world_y;
    add_preview_arc(*plan, gravity, extent, target_x, target_y, true, lob_preview, overlay);
    add_preview_arc(*plan, gravity, extent, target_x, target_y, false, flat_preview, overlay);
    overlay.add_cross(render::Point2{target_x, target_y}, 0.9F, flat_preview);
}

}

void draw_towers_hud(const studio::HudContext& context) {
    const samples::towers::Summary summary = samples::towers::summarize(*context.state->simulation);
    draw_summary(context, summary);
    draw_history(context);
    if ((context.hud_flags & details_flag) != 0U) {
        draw_details(context, summary);
    }
    hud_hint_bar(context, bindings);
}

void map_towers_input(const studio::ViewportInput& input, const sim::SceneState& state,
                      std::vector<sim::ComponentEdit>& edits) {
    if (!state.simulation) {
        return;
    }
    const bool primary = input.pressed(studio::HookButton::primary);
    const bool secondary = input.pressed(studio::HookButton::secondary);
    if (!primary && !secondary) {
        return;
    }
    const sim::ComponentEdit key = samples::towers::launch_edit(0);
    const std::optional<sim::ComponentEdit> queued = sim::pending_edit_for(state, key);
    const std::uint64_t current = queued ? queued->bits : samples::towers::control_bits(*state.simulation);
    samples::towers::LaunchCommand command;
    command.x = input.world_x;
    command.y = input.world_y;
    command.lob = !primary && secondary;
    command.serial = static_cast<std::uint32_t>((samples::towers::serial_of(current) + 1ULL) % serial_modulus);
    edits.push_back(samples::towers::launch_edit(
        samples::towers::encode_launch(command, samples::towers::extent_of(*state.simulation))));
}

const studio::SceneHooks& rubble_towers_hooks() noexcept {
    static const studio::SceneHooks hooks = [] {
        studio::SceneHooks result;
        result.scene = samples::towers::scene_name;
        result.draw_hud = &draw_towers_hud;
        result.map_input = &map_towers_input;
        result.claims_primary_button = true;
        result.hides_camera_readout = true;
        result.history_depth = samples::towers::default_history_depth;
        result.history_keys = true;
        result.hides_world_grid = true;
        result.bindings = bindings;
        result.map_hud_flags = &map_towers_flags;
        result.draw_overlay = &draw_towers_overlay;
        return result;
    }();
    return hooks;
}

}
