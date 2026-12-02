#include "strata/samples_ui/last_block_hooks.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <utility>
#include <vector>

#include "strata/core/math_functions.h"
#include "strata/samples/last_block.h"
#include "strata/samples_ui/hud_style.h"

namespace strata::samples_ui {
namespace {

namespace block = samples::block;

constexpr float bar_background_alpha = 0.86F;
constexpr float status_card_width = 206.0F;
constexpr float benchmark_card_width = 262.0F;
constexpr float controls_card_width = 262.0F;
constexpr float controls_stack_offset = 58.0F;
constexpr float controls_below_benchmark = 280.0F;
constexpr float defeat_card_width = 300.0F;
constexpr float bar_button_width = 124.0F;
constexpr float size_button_width = 58.0F;
constexpr double bytes_per_megabyte = 1.0e6;
constexpr double milliseconds_per_second = 1000.0;
constexpr std::uint32_t ticks_per_second = 60;
constexpr float flow_arrow_fraction = 0.36F;
constexpr float minimum_arrow_pixels = 16.0F;
constexpr studio::HudColor build_tint{0.50F, 0.80F, 1.0F, 1.0F};
constexpr studio::HudColor defence_tint{0.45F, 0.90F, 0.66F, 1.0F};
constexpr studio::HudColor defeat_tint{1.0F, 0.42F, 0.36F, 1.0F};
constexpr studio::HudColor rewind_tint{1.0F, 0.74F, 0.32F, 1.0F};
constexpr studio::HudColor muted_tint{0.62F, 0.66F, 0.74F, 1.0F};
constexpr render::Rgba flow_color{90, 190, 255, 150};
constexpr render::Rgba range_color{110, 220, 255, 120};
constexpr render::Rgba blast_range_color{190, 170, 255, 120};
constexpr render::Rgba wall_outline_color{255, 226, 150, 220};
constexpr render::Rgba gate_outline_color{255, 96, 110, 220};
constexpr render::Rgba ghost_allowed_color{120, 240, 150, 255};
constexpr render::Rgba ghost_refused_color{255, 96, 96, 255};
constexpr render::Rgba hover_color{236, 240, 250, 230};
constexpr render::Rgba road_color{255, 140, 100, 120};
constexpr std::uint32_t road_dash_cells = 2;
constexpr float ghost_inset = 0.35F;
constexpr std::uint32_t ring_segments = 40;
constexpr float full_turn = 6.2831853F;

constexpr std::array<studio::HudGlyph, block::walker_kind_count> walker_glyphs = {
    studio::HudGlyph::dart, studio::HudGlyph::diamond, studio::HudGlyph::chevron};

constexpr std::array<studio::HookBinding, 7> bindings = {{
    studio::HookBinding{"1, 2, 3, 4, X", "Pick a build tool"},
    studio::HookBinding{"Left click", "Use the tool"},
    studio::HookBinding{"Left drag", "Move unit or pan"},
    studio::HookBinding{"B, N, Z", "Start, new, horde"},
    studio::HookBinding{"Left (hold)", "Rewind, then resume"},
    studio::HookBinding{"Right, Q, E", "Forward, -2 s, play"},
    studio::HookBinding{"V, G, H", "Stats, layers, keys"},
}};

struct PointerCell {
    bool inside = false;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

PointerCell cell_at(const block::CityMap& city, float world_x, float world_y) noexcept {
    PointerCell cell;
    if (world_x < 0.0F || world_y < 0.0F || world_x >= city.width() || world_y >= city.height()) {
        return cell;
    }
    cell.inside = true;
    cell.x = static_cast<std::uint32_t>(world_x / block::cell_size);
    cell.y = static_cast<std::uint32_t>(world_y / block::cell_size);
    return cell;
}

const char* phase_text(block::Phase phase) noexcept {
    switch (phase) {
    case block::Phase::build:
        return "BUILD";
    case block::Phase::defence:
        return "DEFENCE";
    case block::Phase::defeat:
        return "DEFEAT";
    case block::Phase::paused:
        return "PAUSED";
    }
    return "";
}

studio::HudColor phase_tint(block::Phase phase) noexcept {
    switch (phase) {
    case block::Phase::build:
        return build_tint;
    case block::Phase::defence:
        return defence_tint;
    case block::Phase::defeat:
        return defeat_tint;
    case block::Phase::paused:
        return rewind_tint;
    }
    return muted_tint;
}

const char* result_text(block::CommandResult result) noexcept {
    switch (result) {
    case block::CommandResult::none:
        return "none yet";
    case block::CommandResult::accepted:
        return "accepted";
    case block::CommandResult::wrong_phase:
        return "not in this phase";
    case block::CommandResult::no_budget:
        return "budget used up";
    case block::CommandResult::occupied:
        return "cell is occupied";
    case block::CommandResult::nothing_there:
        return "nothing there";
    case block::CommandResult::outside:
        return "not a valid cell";
    case block::CommandResult::at_limit:
        return "horde limit reached";
    case block::CommandResult::walkers_there:
        return "walkers stand there";
    case block::CommandResult::too_close:
        return "too close to the core";
    }
    return "";
}

block::CommandKind tool_order(BlockTool tool) noexcept {
    switch (tool) {
    case BlockTool::wood_wall:
        return block::CommandKind::place_wood_wall;
    case BlockTool::brick_wall:
        return block::CommandKind::place_brick_wall;
    case BlockTool::gunner:
        return block::CommandKind::place_gunner;
    case BlockTool::rocketeer:
        return block::CommandKind::place_rocketeer;
    case BlockTool::remove_wall:
        return block::CommandKind::remove_wall;
    case BlockTool::spawn_point:
        return block::CommandKind::place_spawn;
    case BlockTool::move_unit:
    case BlockTool::none:
        break;
    }
    return block::CommandKind::none;
}

block::CommandKind order_of_tool_at(const sim::SceneSimulation& simulation, BlockTool tool, std::uint32_t x,
                                    std::uint32_t y) {
    if (tool != BlockTool::remove_wall) {
        return tool_order(tool);
    }
    for (const block::CellRect& area : block::spawn_points_of(simulation)) {
        if (x >= area.x && y >= area.y && x < area.x + area.width && y < area.y + area.height) {
            return block::CommandKind::remove_spawn;
        }
    }
    return block::CommandKind::remove_wall;
}

bool placing_phase(const block::Summary& summary) noexcept {
    return summary.phase == block::Phase::build || summary.phase == block::Phase::paused;
}

const block::UnitView* unit_on(const std::vector<block::UnitView>& units, PointerCell cell) noexcept {
    for (const block::UnitView& unit : units) {
        if (cell.inside && unit.x == cell.x && unit.y == cell.y) {
            return &unit;
        }
    }
    return nullptr;
}

block::PlayerCommand order_at(block::CommandKind kind, PointerCell to, PointerCell from = {}) noexcept {
    return block::PlayerCommand{kind, to.x, to.y, from.x, from.y, 0};
}

studio::HudColor to_hud(sim::Color8 color) noexcept {
    return studio::HudColor{static_cast<float>(color.r) / 255.0F, static_cast<float>(color.g) / 255.0F,
                            static_cast<float>(color.b) / 255.0F, 1.0F};
}

void format_survival(char* text, std::size_t size, std::uint64_t defence_ticks) {
    const std::uint64_t seconds = defence_ticks / ticks_per_second;
    const std::uint64_t tenths = defence_ticks % ticks_per_second * 10 / ticks_per_second;
    std::snprintf(text, size, "%llu:%02llu.%llu", static_cast<unsigned long long>(seconds / 60),
                  static_cast<unsigned long long>(seconds % 60), static_cast<unsigned long long>(tenths));
}

const char* thread_word(std::uint32_t threads) noexcept {
    return threads == 1 ? "thread" : "threads";
}

bool defence_has_begun(const block::Summary& summary) noexcept {
    return summary.defence_ticks > 0 || summary.phase == block::Phase::defence;
}

const char* phase_caption(const block::Summary& summary) noexcept {
    if (summary.phase == block::Phase::build) {
        return "Build your defence";
    }
    if (summary.phase == block::Phase::defeat) {
        return "Survived until the end";
    }
    return "Survived so far";
}

void draw_walker_legend(const block::Summary& summary) {
    char text[32];
    studio::hud_push_font(studio::HudFont::small);
    for (std::uint32_t kind = 0; kind < block::walker_kind_count; ++kind) {
        std::snprintf(text, sizeof(text), "%u", summary.walkers_by_kind[kind]);
        hud_legend_row(to_hud(block::walker_definitions[kind].color), walker_glyphs[kind],
                       block::walker_definitions[kind].name.data(), text);
    }
    studio::hud_pop_font();
}

void draw_battle_rows(const block::Summary& summary) {
    char text[32];
    studio::hud_push_font(studio::HudFont::small);
    std::snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(summary.kills));
    hud_small_row("Stopped", text);
    if (summary.breaches > 0) {
        std::snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(summary.breaches));
        hud_small_row("Reached the colony", text);
    }
    if (summary.pressing > 0) {
        std::snprintf(text, sizeof(text), "%u", summary.pressing);
        hud_small_row("Pushing on walls", text);
    }
    if (summary.going_around > 0) {
        std::snprintf(text, sizeof(text), "%u", summary.going_around);
        hud_small_row("Looking for a way round", text);
    }
    studio::hud_pop_font();
}

void draw_status_card(const studio::HudContext& context, const block::Summary& summary) {
    if (begin_hud_card(context, "block_status", HudCardSpec{HudCorner::top_left, status_card_width, 0.0F, 0.0F, true})) {
        hud_caption(phase_caption(summary));
        char text[64];
        format_survival(text, sizeof(text), summary.defence_ticks);
        hud_headline(text);
        hud_chip(phase_text(summary.phase), phase_tint(summary.phase), studio::HudChip{true, false});
        if (summary.autoplay) {
            hud_chip("scripted", muted_tint, studio::HudChip{false, true});
        }
        hud_spacer(6.0F);
        const float core = static_cast<float>(std::max(summary.core_health, 0)) /
                           static_cast<float>(block::core_full_health);
        std::snprintf(text, sizeof(text), "%.0f %%", static_cast<double>(core) * 100.0);
        hud_meter("Colony", core, text);
        if (defence_has_begun(summary) || summary.walkers > 0) {
            draw_walker_legend(summary);
            draw_battle_rows(summary);
        }
    }
    end_hud_card();
}

void draw_history_chip(const studio::HudContext& context) {
    const studio::HistoryReadout& history = context.readout.history;
    if (!history.enabled || !history.has_ring || !history.rewound) {
        return;
    }
    if (begin_hud_card(context, "block_rewind", HudCardSpec{HudCorner::top_center, 0.0F, 0.0F, 0.0F, true})) {
        char text[64];
        std::snprintf(text, sizeof(text), "REWOUND  %llu of %llu", static_cast<unsigned long long>(history.tick),
                      static_cast<unsigned long long>(history.high_water));
        hud_chip(text, rewind_tint, studio::HudChip{true, false});
        studio::hud_push_font(studio::HudFont::small);
        hud_caption("Release Left to play on from here");
        studio::hud_pop_font();
    }
    end_hud_card();
}

void draw_benchmark_strip(const studio::HudContext& context) {
    const studio::HudReadout& readout = context.readout;
    if (begin_hud_card(context, "block_benchmark_strip", HudCardSpec{HudCorner::top_right, 0.0F, 0.0F, 0.0F, true})) {
        char text[128];
        studio::hud_push_font(studio::HudFont::small);
        if (!readout.frame.synthetic && readout.tick_samples > 0 && readout.frame.samples > 0 &&
            readout.frame.frame_ms_mean > 0.0) {
            std::snprintf(text, sizeof(text), "%.0f fps   tick %.2f ms   %zu entities",
                          milliseconds_per_second / readout.frame.frame_ms_mean, readout.tick_ms_mean,
                          readout.entities);
        } else {
            std::snprintf(text, sizeof(text), "%zu entities on %u %s", readout.entities, readout.threads,
                          thread_word(readout.threads));
        }
        studio::hud_right_text(hud_paint().text, text);
        const studio::HistoryReadout& history = readout.history;
        if (history.enabled && history.has_ring) {
            std::snprintf(text, sizeof(text), "%s, %u of %u ticks kept   V more",
                          history.rewound ? "Rewound" : "Live", history.occupancy, history.capacity);
        } else if (context.state->entity_count > block::rewind_walker_limit) {
            std::snprintf(text, sizeof(text), "Rewind off at this horde size   V more");
        } else {
            std::snprintf(text, sizeof(text), "History off   V more");
        }
        studio::hud_right_text(hud_paint().muted, text);
        studio::hud_pop_font();
    }
    end_hud_card();
}

void draw_benchmark_card(const studio::HudContext& context, const block::Summary& summary) {
    const studio::HudReadout& readout = context.readout;
    if (begin_hud_card(context, "block_benchmark",
                       HudCardSpec{HudCorner::top_right, benchmark_card_width, 0.0F, 0.0F, true})) {
        hud_caption("Benchmark   V hides");
        char text[96];
        studio::hud_push_font(studio::HudFont::small);
        if (readout.frame.synthetic) {
            hud_small_row("Timing", "off while capturing");
        } else {
            if (readout.frame.samples > 0 && readout.frame.frame_ms_mean > 0.0) {
                std::snprintf(text, sizeof(text), "%.0f fps  %.2f ms  p95 %.2f",
                              milliseconds_per_second / readout.frame.frame_ms_mean, readout.frame.frame_ms_mean,
                              readout.frame.frame_ms_p95);
                hud_small_row("Frame", text);
            }
            if (readout.tick_samples > 0) {
                std::snprintf(text, sizeof(text), "%.2f ms  p95 %.2f", readout.tick_ms_mean, readout.tick_ms_p95);
                hud_small_row("Tick", text);
            }
            if (readout.frame.has_render_times) {
                std::snprintf(text, sizeof(text), "build %.2f  submit %.2f ms", readout.frame.build_ms,
                              readout.frame.submit_ms);
                hud_small_row("Render", text);
            }
        }
        std::snprintf(text, sizeof(text), "%zu", readout.entities);
        hud_small_row("Live entities", text);
        std::snprintf(text, sizeof(text), "%u, %u", summary.walkers, summary.rockets);
        hud_small_row("Walkers, rockets", text);
        std::snprintf(text, sizeof(text), "%u, %u", summary.units, summary.walls);
        hud_small_row("Units, walls", text);
        std::snprintf(text, sizeof(text), "%u", readout.threads);
        hud_small_row("Threads", text);
        if (readout.has_state_hash) {
            std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(readout.state_hash));
            hud_small_row("State hash", text);
        }
        std::snprintf(text, sizeof(text), "%u this tick", summary.structural_changes);
        hud_small_row("Structural changes", text);
        const studio::HistoryReadout& history = readout.history;
        if (history.enabled && history.has_ring) {
            if (history.rewound) {
                std::snprintf(text, sizeof(text), "rewound, %llu of %llu",
                              static_cast<unsigned long long>(history.tick),
                              static_cast<unsigned long long>(history.high_water));
            } else {
                std::snprintf(text, sizeof(text), "live, %u of %u ticks", history.occupancy, history.capacity);
            }
            hud_small_row("History", text);
            if (readout.snapshot.available) {
                std::snprintf(text, sizeof(text), "%.1f MB, %.0f %% dirty chunks",
                              static_cast<double>(history.live_bytes) / bytes_per_megabyte,
                              100.0 * readout.snapshot.dirty_chunk_ratio);
            } else {
                std::snprintf(text, sizeof(text), "%.1f MB",
                              static_cast<double>(history.live_bytes) / bytes_per_megabyte);
            }
            hud_small_row("Snapshots", text);
        } else {
            hud_small_row("History", "off");
        }
        hud_small_row("Render backend", readout.frame.backend.data());
        studio::hud_pop_font();
    }
    end_hud_card();
}

void draw_controls_card(const studio::HudContext& context) {
    const bool below_table = (context.hud_flags & block_flag_benchmark) != 0;
    const HudCardSpec spec{HudCorner::top_right, controls_card_width,
                           below_table ? controls_below_benchmark : controls_stack_offset, 0.0F, true};
    if (begin_hud_card(context, "block_controls", spec)) {
        hud_caption("Keys   H hides");
        studio::hud_push_font(studio::HudFont::small);
        hud_small_row("1  2", "wood wall, brick wall");
        hud_small_row("3  4", "gunner, rocketeer");
        hud_small_row("X", "remove a wall or spawn point");
        hud_small_row("Left click", "use the tool");
        hud_small_row("Left drag", "move a unit, else pan");
        hud_small_row("Wheel", "zoom");
        hud_small_row("B", "start, pause, resume");
        hud_small_row("N", "new game");
        hud_small_row("Z", "call a horde to every gate");
        hud_small_row("Left (hold)", "rewind, release to play on");
        hud_small_row("V  G", "benchmark, debug layers");
        studio::hud_pop_font();
    }
    end_hud_card();
}

std::uint64_t next_serial(const sim::SceneState& state) {
    const std::optional<sim::ComponentEdit> queued = sim::pending_edit_for(state, block::command_edit(0));
    const std::uint64_t current = queued ? queued->bits : block::control_bits(*state.simulation);
    return (block::decode_command(current).serial + 1ULL) % block::command_serial_modulus;
}

void push_command(const sim::SceneState& state, std::vector<sim::ComponentEdit>& edits, block::CommandKind kind,
                  PointerCell to = {}, PointerCell from = {}) {
    edits.push_back(block::command_edit(block::encode_command(
        block::PlayerCommand{kind, to.x, to.y, from.x, from.y, static_cast<std::uint32_t>(next_serial(state))})));
}

bool unit_stands_on(const sim::SceneSimulation& simulation, PointerCell cell) {
    return unit_on(block::units_of(simulation), cell) != nullptr;
}

PointerCell picked_cell(std::uint32_t flags) noexcept {
    const BlockPick pick = block_pick_of(flags);
    return PointerCell{true, pick.x, pick.y};
}

std::uint32_t settled_flags(const sim::SceneSimulation& simulation, const block::Summary& summary,
                            std::uint32_t flags) {
    if (summary.autoplay || summary.phase == block::Phase::defeat) {
        return with_block_menu(with_block_tool(flags, BlockTool::none), BlockMenu::none);
    }
    const BlockTool tool = block_tool_of(flags);
    const bool places = tool_order(tool) != block::CommandKind::none;
    const bool stale_pick = tool == BlockTool::move_unit && !unit_stands_on(simulation, picked_cell(flags));
    const bool closed = places && !placing_phase(summary);
    const bool too_late = (tool == BlockTool::remove_wall || tool == BlockTool::spawn_point) &&
                          summary.phase != block::Phase::build;
    return stale_pick || closed || too_late ? with_block_tool(flags, BlockTool::none) : flags;
}

struct Bar {
    const studio::HudContext& context;
    const block::Summary& summary;
    std::uint32_t flags = 0;

    void set_flags(std::uint32_t next) {
        flags = next;
        if (context.output != nullptr) {
            context.output->hud_flags = next;
        }
    }

    void order(block::CommandKind kind) const {
        const sim::SceneState& state = *context.state;
        if (context.output == nullptr || block::scripted_order_is_due(*state.simulation, state.tick)) {
            return;
        }
        context.output->edits.clear();
        push_command(state, context.output->edits, kind);
    }

    void pick_tool(BlockTool tool, BlockMenu menu) {
        const BlockTool next = block_tool_of(flags) == tool ? BlockTool::none : tool;
        set_flags(with_block_menu(with_block_tool(flags, next), menu));
    }

    void toggle_menu(BlockMenu menu) {
        const BlockMenu next = block_menu_of(flags) == menu ? BlockMenu::none : menu;
        const bool keeps_tool = block_tool_of(flags) == BlockTool::move_unit;
        set_flags(with_block_menu(keeps_tool ? flags : with_block_tool(flags, BlockTool::none), next));
    }
};

studio::HudButton bar_button(bool same_line, bool selected = false, bool enabled = true) noexcept {
    studio::HudButton button;
    button.selected = selected;
    button.enabled = enabled;
    button.width = bar_button_width;
    button.same_line = same_line;
    return button;
}

void draw_wall_types(Bar& bar) {
    const block::Summary& summary = bar.summary;
    const BlockTool tool = block_tool_of(bar.flags);
    char label[48];
    constexpr std::array<BlockTool, block::wall_kind_count> tools = {BlockTool::wood_wall, BlockTool::brick_wall};
    constexpr std::array<std::string_view, block::wall_kind_count> ids = {"wood", "brick"};
    for (std::uint32_t kind = 0; kind < block::wall_kind_count; ++kind) {
        std::snprintf(label, sizeof(label), "%s  %u/%u", block::wall_definitions[kind].name.data(),
                      summary.walls_used_by_kind[kind], summary.wall_budget_by_kind[kind]);
        const bool left = summary.walls_used_by_kind[kind] < summary.wall_budget_by_kind[kind];
        if (hud_button(bar.context, ids[kind], label, bar_button(kind > 0, tool == tools[kind], left))) {
            bar.pick_tool(tools[kind], BlockMenu::walls);
        }
    }
    if (summary.phase == block::Phase::build &&
        hud_button(bar.context, "remove", "Remove", bar_button(true, tool == BlockTool::remove_wall))) {
        bar.pick_tool(BlockTool::remove_wall, BlockMenu::walls);
    }
}

void draw_unit_types(Bar& bar) {
    const block::Summary& summary = bar.summary;
    const BlockTool tool = block_tool_of(bar.flags);
    char label[48];
    constexpr std::array<BlockTool, block::unit_kind_count> tools = {BlockTool::gunner, BlockTool::rocketeer};
    constexpr std::array<std::string_view, block::unit_kind_count> ids = {"gunner", "rocketeer"};
    for (std::uint32_t kind = 0; kind < block::unit_kind_count; ++kind) {
        std::snprintf(label, sizeof(label), "%s  %u/%u", block::unit_definitions[kind].name.data(),
                      summary.units_used_by_kind[kind], summary.unit_budget_by_kind[kind]);
        const bool left = summary.units_used_by_kind[kind] < summary.unit_budget_by_kind[kind];
        if (hud_button(bar.context, ids[kind], label, bar_button(kind > 0, tool == tools[kind], left))) {
            bar.pick_tool(tools[kind], BlockMenu::units);
        }
    }
}

void draw_spawn_types(Bar& bar) {
    const block::Summary& summary = bar.summary;
    const BlockTool tool = block_tool_of(bar.flags);
    char label[48];
    std::snprintf(label, sizeof(label), "Spawn point  %u/%u", summary.spawn_points, block::spawn_point_limit);
    const bool left = summary.spawn_points < block::spawn_point_limit;
    if (hud_button(bar.context, "spawn", label, bar_button(false, tool == BlockTool::spawn_point, left))) {
        bar.pick_tool(BlockTool::spawn_point, BlockMenu::spawns);
    }
    if (hud_button(bar.context, "remove", "Remove", bar_button(true, tool == BlockTool::remove_wall))) {
        bar.pick_tool(BlockTool::remove_wall, BlockMenu::spawns);
    }
}

const char* tool_name(BlockTool tool) noexcept {
    switch (tool) {
    case BlockTool::wood_wall:
        return "Wood wall";
    case BlockTool::brick_wall:
        return "Brick wall";
    case BlockTool::gunner:
        return "Gunner";
    case BlockTool::rocketeer:
        return "Rocketeer";
    case BlockTool::remove_wall:
        return "Remove";
    case BlockTool::spawn_point:
        return "Spawn point";
    case BlockTool::move_unit:
    case BlockTool::none:
        break;
    }
    return "";
}

void draw_pointer_line(const studio::HudContext& context, const block::Summary& summary) {
    const BlockTool tool = block_tool_of(context.hud_flags);
    const block::CommandKind order = tool_order(tool);
    const block::CityMap* city = block::city_of(*context.state->simulation);
    char text[96];
    if (order != block::CommandKind::none && city != nullptr && context.input != nullptr && context.input->hovered) {
        const PointerCell cell = cell_at(*city, context.input->world_x, context.input->world_y);
        if (cell.inside) {
            const block::OrderPreview preview = block::preview_order(
                *context.state->simulation,
                order_at(order_of_tool_at(*context.state->simulation, tool, cell.x, cell.y), cell));
            const bool allowed = preview.result == block::CommandResult::accepted;
            std::snprintf(text, sizeof(text), "%s: %s", tool_name(tool),
                          allowed ? "click to place" : result_text(preview.result));
            hud_chip(text, allowed ? defence_tint : defeat_tint, studio::HudChip{false, false});
            return;
        }
    }
    if (summary.last_result != block::CommandResult::none && summary.last_result != block::CommandResult::accepted) {
        std::snprintf(text, sizeof(text), "Last order refused: %s", result_text(summary.last_result));
        hud_chip(text, defeat_tint, studio::HudChip{false, false});
        return;
    }
    if (summary.phase == block::Phase::build) {
        hud_caption("Dashed lines show the roads the hordes will take");
    } else {
        hud_caption("Click a unit, then a free cell, to move it");
    }
}

void draw_placing_bar(Bar& bar) {
    const block::Summary& summary = bar.summary;
    const BlockMenu menu = block_menu_of(bar.flags);
    studio::hud_push_font(studio::HudFont::small);
    draw_pointer_line(bar.context, summary);
    studio::hud_pop_font();
    if (menu == BlockMenu::walls) {
        draw_wall_types(bar);
    }
    if (menu == BlockMenu::units) {
        draw_unit_types(bar);
    }
    if (menu == BlockMenu::spawns && summary.phase == block::Phase::build) {
        draw_spawn_types(bar);
    }
    char label[48];
    std::snprintf(label, sizeof(label), "Walls  %u/%u", summary.walls_used, summary.wall_budget);
    if (hud_button(bar.context, "walls", label, bar_button(false, menu == BlockMenu::walls))) {
        bar.toggle_menu(BlockMenu::walls);
    }
    std::snprintf(label, sizeof(label), "Units  %u/%u", summary.units_used, summary.unit_budget);
    if (hud_button(bar.context, "units", label, bar_button(true, menu == BlockMenu::units))) {
        bar.toggle_menu(BlockMenu::units);
    }
    if (summary.phase == block::Phase::build) {
        std::snprintf(label, sizeof(label), "Spawns  %u/%u", summary.spawn_points, block::spawn_point_limit);
        if (hud_button(bar.context, "spawns", label, bar_button(true, menu == BlockMenu::spawns))) {
            bar.toggle_menu(BlockMenu::spawns);
        }
    }
    if (hud_button(bar.context, "start", summary.phase == block::Phase::build ? "Start" : "Resume",
                   bar_button(true))) {
        bar.order(block::CommandKind::start_defence);
    }
}

void draw_bar_notes(const studio::HudContext& context, const block::Summary& summary, const Bar& bar) {
    studio::hud_push_font(studio::HudFont::small);
    if (!context.readout.editor_playing && !context.readout.frame.synthetic) {
        hud_chip("The editor is paused (Space), orders wait", rewind_tint, studio::HudChip{false, false});
    }
    if (block_tool_of(bar.flags) == BlockTool::move_unit) {
        hud_chip("Click where the picked unit should go", build_tint, studio::HudChip{false, false});
    }
    if (summary.autoplay) {
        hud_caption("Scripted defence. Take over to build your own.");
    } else if (!placing_phase(summary)) {
        hud_caption("Drag a unit to move it. Z calls a horde.");
    }
    studio::hud_pop_font();
}

void draw_horde_sizes(const studio::HudContext& context) {
    struct Choice {
        std::uint32_t walkers = 0;
        const char* id = "";
        const char* label = "";
    };
    static constexpr std::array<Choice, block::horde_sizes.size() + 1> choices = {{
        Choice{0, "size_game", "Game"},
        Choice{block::horde_sizes[0], "size_200k", "200k"},
        Choice{block::horde_sizes[1], "size_300k", "300k"},
        Choice{block::horde_sizes[2], "size_400k", "400k"},
        Choice{block::horde_sizes[3], "size_500k", "500k"},
        Choice{block::horde_sizes[4], "size_1m", "1M"},
    }};
    const std::uint32_t held = std::min(context.state->entity_count, block::maximum_stress_walkers);
    studio::hud_push_font(studio::HudFont::small);
    hud_caption("Horde held on the map. 500k and 1M run without rewind.");
    studio::hud_pop_font();
    for (std::size_t index = 0; index < choices.size(); ++index) {
        const Choice& choice = choices[index];
        studio::HudButton button;
        button.selected = held == choice.walkers;
        button.width = size_button_width;
        button.same_line = index > 0;
        if (hud_button(context, choice.id, choice.label, button) && context.output != nullptr &&
            held != choice.walkers) {
            context.output->restart_entities = choice.walkers;
        }
    }
}

void draw_action_bar(const studio::HudContext& context, const block::Summary& summary) {
    Bar bar{context, summary, context.hud_flags};
    if (begin_hud_card(context, "block_bar",
                       HudCardSpec{HudCorner::bottom_center, 0.0F, 0.0F, bar_background_alpha, true})) {
        draw_bar_notes(context, summary, bar);
        if (summary.autoplay) {
            if (hud_button(context, "play_yourself", "Play yourself", bar_button(false))) {
                bar.order(block::CommandKind::new_game);
                bar.set_flags(with_block_menu(with_block_tool(bar.flags, BlockTool::wood_wall), BlockMenu::walls));
            }
            if (summary.phase == block::Phase::defence &&
                hud_button(context, "horde", "Call a horde", bar_button(true))) {
                bar.order(block::CommandKind::call_horde);
            }
            draw_horde_sizes(context);
        } else if (placing_phase(summary)) {
            draw_placing_bar(bar);
            if (summary.phase == block::Phase::build) {
                draw_horde_sizes(context);
            }
        } else {
            if (hud_button(context, "pause", "Pause", bar_button(false))) {
                bar.order(block::CommandKind::pause_defence);
            }
            if (hud_button(context, "horde", "Call a horde", bar_button(true))) {
                bar.order(block::CommandKind::call_horde);
            }
        }
    }
    end_hud_card();
}

void draw_defeat_card(const studio::HudContext& context, const block::Summary& summary) {
    if (begin_hud_card(context, "block_defeat",
                       HudCardSpec{HudCorner::bottom_center, defeat_card_width, 0.0F, bar_background_alpha, true})) {
        hud_caption("The colony has fallen");
        char text[64];
        format_survival(text, sizeof(text), summary.defence_ticks);
        hud_headline(text);
        studio::hud_push_font(studio::HudFont::small);
        std::snprintf(text, sizeof(text), "%llu", static_cast<unsigned long long>(summary.kills));
        hud_small_row("Walkers stopped", text);
        std::snprintf(text, sizeof(text), "%u", summary.peak_walkers);
        hud_small_row("Largest horde", text);
        hud_caption("Hold Left to rewind and try again from there");
        studio::hud_pop_font();
        if (hud_button(context, "new_game", "New game", bar_button(false)) && context.output != nullptr) {
            context.output->edits.clear();
            push_command(*context.state, context.output->edits, block::CommandKind::new_game);
            context.output->hud_flags =
                with_block_menu(with_block_tool(context.hud_flags, BlockTool::wood_wall), BlockMenu::walls);
        }
    }
    end_hud_card();
}

void add_cell_outline(render::DebugOverlay& overlay, const block::CellRect& rect, render::Rgba color) {
    overlay.add_rectangle(
        render::Point2{static_cast<float>(rect.x) * block::cell_size, static_cast<float>(rect.y) * block::cell_size},
        render::Point2{static_cast<float>(rect.x + rect.width) * block::cell_size,
                       static_cast<float>(rect.y + rect.height) * block::cell_size},
        color);
}

void add_flow_arrows(const studio::OverlayContext& context, const block::CityMap& city,
                     render::DebugOverlay& overlay) {
    const std::vector<std::uint8_t> cells = block::flow_cells_of(*context.state->simulation);
    if (cells.size() != city.cells.size()) {
        return;
    }
    const float pixels_per_cell = context.camera.camera.scale * block::cell_size;
    const std::uint32_t stride =
        pixels_per_cell >= minimum_arrow_pixels
            ? 1U
            : static_cast<std::uint32_t>(minimum_arrow_pixels / std::max(pixels_per_cell, 0.01F)) + 1U;
    const render::Point2 low = render::pixel_to_world(context.camera.camera, render::Point2{0.0F, 0.0F},
                                                      context.camera.target_width, context.camera.target_height);
    const render::Point2 high = render::pixel_to_world(
        context.camera.camera,
        render::Point2{static_cast<float>(context.camera.target_width),
                       static_cast<float>(context.camera.target_height)},
        context.camera.target_width, context.camera.target_height);
    const auto clamp_cell = [](float world, std::uint32_t count) {
        const float cell = world / block::cell_size;
        return cell <= 0.0F ? 0U : std::min(static_cast<std::uint32_t>(cell), count - 1);
    };
    const std::uint32_t first_x = clamp_cell(std::min(low.x, high.x), city.columns) / stride * stride;
    const std::uint32_t last_x = clamp_cell(std::max(low.x, high.x), city.columns);
    const std::uint32_t first_y = clamp_cell(std::min(low.y, high.y), city.rows) / stride * stride;
    const std::uint32_t last_y = clamp_cell(std::max(low.y, high.y), city.rows);
    const float reach = block::cell_size * flow_arrow_fraction * static_cast<float>(stride);
    for (std::uint32_t y = first_y; y <= last_y; y += stride) {
        for (std::uint32_t x = first_x; x <= last_x; x += stride) {
            const std::uint32_t direction = cells[city.index_of(x, y)] & block::flow_direction_mask;
            if (direction == 0) {
                continue;
            }
            const float center_x = (static_cast<float>(x) + 0.5F) * block::cell_size;
            const float center_y = (static_cast<float>(y) + 0.5F) * block::cell_size;
            const float step_x = static_cast<float>(block::flow_step_x[direction]) * reach;
            const float step_y = static_cast<float>(block::flow_step_y[direction]) * reach;
            overlay.add_arrow(render::Point2{center_x - step_x, center_y - step_y},
                              render::Point2{center_x + step_x, center_y + step_y}, flow_color);
        }
    }
}

void add_debug_layers(const studio::OverlayContext& context, const block::CityMap& city,
                      render::DebugOverlay& overlay) {
    add_flow_arrows(context, city, overlay);
    for (const block::GateInfo& gate : city.gates) {
        add_cell_outline(overlay, gate.cells, gate_outline_color);
    }
    for (const block::WallView& wall : block::walls_of(*context.state->simulation)) {
        add_cell_outline(overlay, wall.cells, wall_outline_color);
    }
    for (const block::UnitView& unit : block::units_of(*context.state->simulation)) {
        const block::UnitDefinition& definition = block::unit_definitions[unit.kind];
        const float center_x = (static_cast<float>(unit.x) + 0.5F) * block::cell_size;
        const float center_y = (static_cast<float>(unit.y) + 0.5F) * block::cell_size;
        overlay.add_rectangle(render::Point2{center_x - definition.range, center_y - definition.range},
                              render::Point2{center_x + definition.range, center_y + definition.range},
                              unit.kind == block::gunner_kind ? range_color : blast_range_color);
    }
}

render::Point2 center_of(PointerCell cell) noexcept {
    return render::Point2{(static_cast<float>(cell.x) + 0.5F) * block::cell_size,
                          (static_cast<float>(cell.y) + 0.5F) * block::cell_size};
}

void add_ring(render::DebugOverlay& overlay, render::Point2 center, float radius, render::Rgba color) {
    render::Point2 previous{center.x + radius, center.y};
    for (std::uint32_t segment = 1; segment <= ring_segments; ++segment) {
        const float angle = full_turn * static_cast<float>(segment) / static_cast<float>(ring_segments);
        const render::Point2 next{center.x + radius * core::math::cos(angle), center.y + radius * core::math::sin(angle)};
        overlay.add_line(previous, next, color);
        previous = next;
    }
}

void add_ghost(render::DebugOverlay& overlay, const block::CellRect& cells, bool allowed) {
    const render::Rgba color = allowed ? ghost_allowed_color : ghost_refused_color;
    const render::Point2 low{static_cast<float>(cells.x) * block::cell_size,
                             static_cast<float>(cells.y) * block::cell_size};
    const render::Point2 high{static_cast<float>(cells.x + cells.width) * block::cell_size,
                              static_cast<float>(cells.y + cells.height) * block::cell_size};
    overlay.add_rectangle(low, high, color);
    overlay.add_rectangle(render::Point2{low.x + ghost_inset, low.y + ghost_inset},
                          render::Point2{high.x - ghost_inset, high.y - ghost_inset}, color);
    if (!allowed) {
        overlay.add_line(low, high, color);
        overlay.add_line(render::Point2{low.x, high.y}, render::Point2{high.x, low.y}, color);
    }
}

void add_unit_reach(render::DebugOverlay& overlay, PointerCell cell, std::uint32_t kind) {
    const block::UnitDefinition& definition = block::unit_definitions[kind];
    const render::Rgba color = kind == block::gunner_kind ? range_color : blast_range_color;
    add_ring(overlay, center_of(cell), definition.range, color);
    if (definition.minimum_range > 0.0F) {
        add_ring(overlay, center_of(cell), definition.minimum_range, color);
    }
}

void add_horde_roads(const studio::OverlayContext& context, const block::CityMap& city,
                     render::DebugOverlay& overlay) {
    const sim::SceneSimulation& simulation = *context.state->simulation;
    const block::Summary summary = block::summarize(simulation);
    if (summary.autoplay || !placing_phase(summary)) {
        return;
    }
    const auto center = [&city](std::uint32_t cell) {
        return center_of(PointerCell{true, cell % city.columns, cell / city.columns});
    };
    for (const std::vector<std::uint32_t>& road : block::gate_roads_of(simulation)) {
        for (std::size_t step = 1; step < road.size(); ++step) {
            if ((step / road_dash_cells) % 2 == 0) {
                overlay.add_line(center(road[step - 1]), center(road[step]), road_color);
            }
        }
    }
}

void add_pointer_feedback(const studio::OverlayContext& context, const block::CityMap& city,
                          render::DebugOverlay& overlay) {
    const studio::ViewportInput* input = context.input;
    if (input == nullptr || !input->hovered) {
        return;
    }
    const sim::SceneSimulation& simulation = *context.state->simulation;
    const block::Summary summary = block::summarize(simulation);
    if (summary.autoplay || summary.phase == block::Phase::defeat) {
        return;
    }
    const std::vector<block::UnitView> units = block::units_of(simulation);
    const PointerCell cell = cell_at(city, input->world_x, input->world_y);
    const BlockTool tool = block_tool_of(context.hud_flags);
    PointerCell from = cell_at(city, input->press_world_x[0], input->press_world_y[0]);
    const block::UnitView* carried = input->down(studio::HookButton::primary) ? unit_on(units, from) : nullptr;
    if (carried == nullptr && tool == BlockTool::move_unit) {
        from = picked_cell(context.hud_flags);
        carried = unit_on(units, from);
    }
    if (carried != nullptr) {
        add_cell_outline(overlay, block::CellRect{from.x, from.y, 1, 1}, hover_color);
        if (!cell.inside || (cell.x == from.x && cell.y == from.y)) {
            return;
        }
        const block::OrderPreview preview =
            block::preview_order(simulation, order_at(block::CommandKind::move_unit, cell, from));
        const bool allowed = preview.result == block::CommandResult::accepted;
        overlay.add_arrow(center_of(from), center_of(cell), allowed ? ghost_allowed_color : ghost_refused_color);
        add_ghost(overlay, preview.cells, allowed);
        if (allowed) {
            add_unit_reach(overlay, cell, carried->kind);
        }
        return;
    }
    if (!cell.inside) {
        return;
    }
    if (const block::UnitView* hovered = unit_on(units, cell)) {
        add_cell_outline(overlay, block::CellRect{cell.x, cell.y, 1, 1}, hover_color);
        add_unit_reach(overlay, cell, hovered->kind);
        return;
    }
    if (!placing_phase(summary) || tool_order(tool) == block::CommandKind::none) {
        return;
    }
    const block::OrderPreview preview = block::preview_order(
        simulation, order_at(order_of_tool_at(simulation, tool, cell.x, cell.y), cell));
    const bool allowed = preview.result == block::CommandResult::accepted;
    add_ghost(overlay, preview.cells, allowed);
    if (allowed && tool == BlockTool::gunner) {
        add_unit_reach(overlay, cell, block::gunner_kind);
    }
    if (allowed && tool == BlockTool::rocketeer) {
        add_unit_reach(overlay, cell, block::rocketeer_kind);
    }
}

}

void draw_block_hud(const studio::HudContext& context) {
    const block::Summary summary = block::summarize(*context.state->simulation);
    draw_status_card(context, summary);
    draw_history_chip(context);
    if ((context.hud_flags & block_flag_benchmark) != 0) {
        draw_benchmark_card(context, summary);
    } else {
        draw_benchmark_strip(context);
    }
    if ((context.hud_flags & block_flag_controls) != 0) {
        draw_controls_card(context);
    }
    if (summary.phase == block::Phase::defeat) {
        draw_defeat_card(context, summary);
    } else {
        draw_action_bar(context, summary);
    }
}

void map_block_input(const studio::ViewportInput& input, const sim::SceneState& state,
                     std::vector<sim::ComponentEdit>& edits) {
    if (!state.simulation || input.modifier_down) {
        return;
    }
    const block::CityMap* city = block::city_of(*state.simulation);
    if (city == nullptr) {
        return;
    }
    if (input.pressed(studio::HookKey::n)) {
        push_command(state, edits, block::CommandKind::new_game);
        return;
    }
    const block::Summary summary = block::summarize(*state.simulation);
    if (input.pressed(studio::HookKey::z) && !block::scripted_order_is_due(*state.simulation, state.tick)) {
        push_command(state, edits, block::CommandKind::call_horde);
        return;
    }
    if (summary.autoplay) {
        return;
    }
    if (input.pressed(studio::HookKey::b)) {
        push_command(state, edits,
                     summary.phase == block::Phase::defence ? block::CommandKind::pause_defence
                                                            : block::CommandKind::start_defence);
        return;
    }
    if (!input.released(studio::HookButton::primary)) {
        return;
    }
    const PointerCell cell = cell_at(*city, input.world_x, input.world_y);
    const PointerCell from = cell_at(*city, input.press_world_x[0], input.press_world_y[0]);
    if (unit_stands_on(*state.simulation, from)) {
        if (cell.inside && (from.x != cell.x || from.y != cell.y)) {
            push_command(state, edits, block::CommandKind::move_unit, cell, from);
        }
        return;
    }
    const BlockTool tool = block_tool_of(input.hud_flags);
    const block::CommandKind order = tool_order(tool);
    const bool clicked = input.hovered && cell.inside && !input.dragged(studio::HookButton::primary);
    if (!clicked || summary.phase == block::Phase::defeat) {
        return;
    }
    const PointerCell picked = picked_cell(input.hud_flags);
    if (tool == BlockTool::move_unit && unit_stands_on(*state.simulation, picked)) {
        push_command(state, edits, block::CommandKind::move_unit, cell, picked);
        return;
    }
    if (order != block::CommandKind::none && placing_phase(summary)) {
        push_command(state, edits, order_of_tool_at(*state.simulation, tool, cell.x, cell.y), cell);
    }
}

bool block_claims_press(const sim::SceneState& state, float world_x, float world_y) {
    if (!state.simulation) {
        return false;
    }
    const block::CityMap* city = block::city_of(*state.simulation);
    if (city == nullptr || block::summarize(*state.simulation).autoplay) {
        return false;
    }
    return unit_stands_on(*state.simulation, cell_at(*city, world_x, world_y));
}

std::uint32_t map_block_flags(const studio::ViewportInput& input, std::uint32_t flags) {
    if (input.modifier_down) {
        return flags;
    }
    if (input.pressed(studio::HookKey::v)) {
        flags ^= block_flag_benchmark;
    }
    if (input.pressed(studio::HookKey::g)) {
        flags ^= block_flag_debug_layers;
    }
    if (input.pressed(studio::HookKey::h)) {
        flags ^= block_flag_controls;
    }
    return flags;
}

std::uint32_t map_block_state_flags(const studio::ViewportInput& input, const sim::SceneState& state,
                                    std::uint32_t flags) {
    if (!state.simulation) {
        return flags;
    }
    const block::Summary summary = block::summarize(*state.simulation);
    flags = settled_flags(*state.simulation, summary, flags);
    const block::CityMap* city = block::city_of(*state.simulation);
    if (input.modifier_down || city == nullptr || summary.autoplay || summary.phase == block::Phase::defeat) {
        return flags;
    }
    struct ToolKey {
        studio::HookKey key;
        BlockTool tool;
        BlockMenu menu;
    };
    constexpr std::array<ToolKey, 5> tool_keys = {{
        {studio::HookKey::one, BlockTool::wood_wall, BlockMenu::walls},
        {studio::HookKey::two, BlockTool::brick_wall, BlockMenu::walls},
        {studio::HookKey::three, BlockTool::gunner, BlockMenu::units},
        {studio::HookKey::four, BlockTool::rocketeer, BlockMenu::units},
        {studio::HookKey::x, BlockTool::remove_wall, BlockMenu::walls},
    }};
    for (const ToolKey& entry : tool_keys) {
        const bool allowed = placing_phase(summary) &&
                             (entry.tool != BlockTool::remove_wall || summary.phase == block::Phase::build);
        if (allowed && input.pressed(entry.key)) {
            const bool same = block_tool_of(flags) == entry.tool;
            flags = with_block_menu(with_block_tool(flags, same ? BlockTool::none : entry.tool), entry.menu);
        }
    }
    if (input.pressed(studio::HookButton::secondary)) {
        flags = with_block_tool(flags, BlockTool::none);
    }
    const PointerCell cell = cell_at(*city, input.world_x, input.world_y);
    const PointerCell from = cell_at(*city, input.press_world_x[0], input.press_world_y[0]);
    const bool clicked = input.released(studio::HookButton::primary) && input.hovered && cell.inside &&
                         from.inside && from.x == cell.x && from.y == cell.y &&
                         !input.dragged(studio::HookButton::primary);
    if (!clicked) {
        return flags;
    }
    const BlockPick pick = block_pick_of(flags);
    const bool moving = block_tool_of(flags) == BlockTool::move_unit;
    if (unit_stands_on(*state.simulation, cell)) {
        const bool same = moving && pick.x == cell.x && pick.y == cell.y;
        return same ? with_block_tool(flags, BlockTool::none)
                    : with_block_pick(with_block_tool(flags, BlockTool::move_unit), BlockPick{cell.x, cell.y});
    }
    return moving ? with_block_tool(flags, BlockTool::none) : flags;
}

void draw_block_overlay(const studio::OverlayContext& context, render::DebugOverlay& overlay) {
    if (context.state == nullptr || !context.state->simulation) {
        return;
    }
    const block::CityMap* city = block::city_of(*context.state->simulation);
    if (city == nullptr) {
        return;
    }
    if ((context.hud_flags & block_flag_debug_layers) != 0) {
        add_debug_layers(context, *city, overlay);
    }
    add_pointer_feedback(context, *city, overlay);
    add_horde_roads(context, *city, overlay);
}

const studio::SceneHooks& last_block_hooks() noexcept {
    static const studio::SceneHooks hooks = [] {
        studio::SceneHooks result;
        result.scene = block::scene_name;
        result.draw_hud = &draw_block_hud;
        result.map_input = &map_block_input;
        result.claims_primary_button = true;
        result.claims_primary_press = &block_claims_press;
        result.map_state_flags = &map_block_state_flags;
        result.hides_camera_readout = true;
        result.hides_world_grid = true;
        result.history_depth = block_history_depth;
        result.history_entity_limit = block::rewind_walker_limit;
        result.history_keys = true;
        result.resume_after_scrub = true;
        result.discard_future_after_scrub = true;
        result.bindings = bindings;
        result.default_hud_flags = block_default_flags;
        result.map_hud_flags = &map_block_flags;
        result.draw_overlay = &draw_block_overlay;
        return result;
    }();
    return hooks;
}

}
