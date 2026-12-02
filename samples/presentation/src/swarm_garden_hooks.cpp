#include "strata/samples_ui/swarm_garden_hooks.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

#include "strata/samples/swarm_garden.h"
#include "strata/samples_ui/hud_style.h"

namespace strata::samples_ui {
namespace {

constexpr std::uint32_t details_flag = 1U;
constexpr float details_card_width = 238.0F;
constexpr float details_stack_offset = 40.0F;
constexpr studio::HudColor in_sync_tint{0.42F, 0.90F, 0.62F, 1.0F};
constexpr studio::HudColor diverged_tint{1.0F, 0.40F, 0.42F, 1.0F};
constexpr studio::HudColor waiting_tint{1.0F, 0.78F, 0.40F, 1.0F};
constexpr studio::HudColor idle_tint{0.62F, 0.66F, 0.70F, 1.0F};

constexpr std::array<studio::HudGlyph, samples::garden::species_count> species_glyphs = {
    studio::HudGlyph::dart, studio::HudGlyph::diamond, studio::HudGlyph::ellipse, studio::HudGlyph::chevron};

constexpr std::array<studio::HookBinding, 6> bindings = {{
    studio::HookBinding{"Left drag", "attract"},
    studio::HookBinding{"Right drag", "repel"},
    studio::HookBinding{"Middle drag", "pan"},
    studio::HookBinding{"Wheel", "zoom"},
    studio::HookBinding{"Ctrl+T", "threads"},
    studio::HookBinding{"H", "details"},
}};

studio::HudColor swatch_of(std::uint32_t species) {
    const sim::Color8 color = samples::garden::species_colors[species];
    return hud_color(color.r, color.g, color.b);
}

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

void draw_legend(const studio::HudContext& context, const samples::garden::Summary& summary) {
    if (begin_hud_card(context, "garden_legend", HudCardSpec{HudCorner::top_left, 0.0F, 0.0F, 0.0F, true})) {
        hud_headline("Swarm Garden");
        char text[48];
        format_count(summary.agents, text, sizeof(text));
        const std::string caption = std::string(text) + " creatures in four species";
        hud_caption(caption.c_str());
        hud_spacer(4.0F);
        for (std::uint32_t species = 0; species < samples::garden::species_count; ++species) {
            format_count(summary.species[species], text, sizeof(text));
            hud_legend_row(swatch_of(species), species_glyphs[species],
                           std::string(samples::garden::species_names[species]).c_str(), text);
        }
    }
    end_hud_card();
}

struct DeterminismLine {
    const char* chip = "";
    studio::HudColor tint;
};

DeterminismLine determinism_line(const studio::MonitorReadout& monitor, char* buffer, std::size_t size) {
    switch (monitor.state) {
    case studio::MonitorState::off:
        return DeterminismLine{"Determinism check off", idle_tint};
    case studio::MonitorState::waiting:
    case studio::MonitorState::catching_up:
        return DeterminismLine{"Shadow catching up", waiting_tint};
    case studio::MonitorState::in_sync:
        return DeterminismLine{"In sync", in_sync_tint};
    case studio::MonitorState::diverged:
        std::snprintf(buffer, size, "Diverged at tick %llu",
                      static_cast<unsigned long long>(monitor.first_diverging_tick));
        return DeterminismLine{buffer, diverged_tint};
    }
    return DeterminismLine{"", idle_tint};
}

const char* thread_word(std::uint32_t threads) {
    return threads == 1 ? "thread" : "threads";
}

void draw_status(const studio::HudContext& context) {
    if (begin_hud_card(context, "garden_status", HudCardSpec{HudCorner::top_right, 0.0F, 0.0F, 0.0F, true})) {
        const studio::MonitorReadout& monitor = context.readout.monitor;
        char chip_text[64];
        const DeterminismLine line = determinism_line(monitor, chip_text, sizeof(chip_text));
        hud_right_chip(line.chip, line.tint, studio::HudChip{true, false});
        char text[96];
        studio::hud_push_font(studio::HudFont::small);
        if (monitor.state == studio::MonitorState::off) {
            std::snprintf(text, sizeof(text), "Live on %u %s", context.readout.threads, thread_word(context.readout.threads));
            studio::hud_right_text(hud_paint().text, text);
        } else {
            std::snprintf(text, sizeof(text), "Live on %u %s, shadow on %u", context.readout.threads,
                          thread_word(context.readout.threads), monitor.shadow_threads);
            studio::hud_right_text(hud_paint().text, text);
            char matched[32];
            char compared[32];
            format_count(monitor.matching_ticks, matched, sizeof(matched));
            format_count(monitor.compared_ticks, compared, sizeof(compared));
            std::snprintf(text, sizeof(text), "%s of %s ticks identical", matched, compared);
            studio::hud_right_text(hud_paint().muted, text);
        }
        studio::hud_pop_font();
    }
    end_hud_card();
}

bool scripted_pointer_enabled(const sim::SceneState& state) {
    const std::vector<double>& values = state.simulation->config().parameters;
    return values.empty() ? samples::garden::parameters[0].default_value != 0.0 : values[0] != 0.0;
}

void draw_details(const studio::HudContext& context, const samples::garden::Summary& summary) {
    const HudCardSpec spec{HudCorner::bottom_left, details_card_width, details_stack_offset, 0.0F, true};
    if (begin_hud_card(context, "garden_details", spec)) {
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
        if (context.readout.monitor.has_hashes) {
            std::snprintf(text, sizeof(text), "%016llx",
                          static_cast<unsigned long long>(context.readout.monitor.live_hash));
            hud_small_row("State hash", text);
        }
        format_count(summary.catches, text, sizeof(text));
        hud_small_row("Catches", text);
        format_count(summary.startled, text, sizeof(text));
        hud_small_row("Startled now", text);
        format_count(summary.resting, text, sizeof(text));
        hud_small_row("Hunters resting", text);
        hud_small_row("Scripted pointer", scripted_pointer_enabled(*context.state) ? "on" : "off");
    }
    end_hud_card();
}

std::uint32_t map_garden_flags(const studio::ViewportInput& input, std::uint32_t flags) {
    if (input.pressed(studio::HookKey::h)) {
        flags ^= details_flag;
    }
    return flags;
}

}

void draw_garden_hud(const studio::HudContext& context) {
    const samples::garden::Summary summary = samples::garden::summarize(*context.state->simulation);
    draw_legend(context, summary);
    draw_status(context);
    if ((context.hud_flags & details_flag) != 0U) {
        draw_details(context, summary);
    }
    hud_hint_bar(context, bindings);
}

void map_garden_input(const studio::ViewportInput& input, const sim::SceneState& state,
                      std::vector<sim::ComponentEdit>& edits) {
    if (!state.simulation) {
        return;
    }
    samples::garden::PointerCommand command;
    command.x = input.world_x;
    command.y = input.world_y;
    command.attract = input.down(studio::HookButton::primary);
    command.repel = input.down(studio::HookButton::secondary);
    const std::uint64_t wanted = samples::garden::encode_pointer(command, samples::garden::extent_of(*state.simulation));
    const sim::ComponentEdit edit = samples::garden::pointer_edit(wanted);
    const std::optional<sim::ComponentEdit> queued = sim::pending_edit_for(state, edit);
    const std::uint64_t current = queued ? queued->bits : samples::garden::pointer_bits(*state.simulation);
    if (wanted != current) {
        edits.push_back(edit);
    }
}

const studio::SceneHooks& swarm_garden_hooks() noexcept {
    static const studio::SceneHooks hooks = [] {
        studio::SceneHooks result;
        result.scene = samples::garden::scene_name;
        result.draw_hud = &draw_garden_hud;
        result.map_input = &map_garden_input;
        result.claims_primary_button = true;
        result.hides_camera_readout = true;
        result.hides_world_grid = true;
        result.bindings = bindings;
        result.map_hud_flags = &map_garden_flags;
        return result;
    }();
    return hooks;
}

}
