#pragma once

#include <cstdint>
#include <vector>

#include "strata/render/debug_overlay.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/scene.h"
#include "strata/studio/scene_hooks.h"

namespace strata::samples_ui {

inline constexpr std::uint32_t block_flag_benchmark = 1U << 0U;
inline constexpr std::uint32_t block_flag_debug_layers = 1U << 1U;
inline constexpr std::uint32_t block_flag_controls = 1U << 2U;
inline constexpr std::uint32_t block_tool_shift = 3;
inline constexpr std::uint32_t block_tool_mask = 7U << block_tool_shift;
inline constexpr std::uint32_t block_menu_shift = 6;
inline constexpr std::uint32_t block_menu_mask = 3U << block_menu_shift;
inline constexpr std::uint32_t block_pick_shift = 8;
inline constexpr std::uint32_t block_pick_bits = 12;
inline constexpr std::uint32_t block_pick_cell_mask = (1U << block_pick_bits) - 1U;
inline constexpr std::uint32_t block_pick_mask = 0xffffffU << block_pick_shift;

enum class BlockTool : std::uint32_t {
    none,
    wood_wall,
    brick_wall,
    gunner,
    rocketeer,
    remove_wall,
    move_unit,
    spawn_point
};
enum class BlockMenu : std::uint32_t { none, walls, units, spawns };

struct BlockPick {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

constexpr BlockTool block_tool_of(std::uint32_t flags) noexcept {
    return static_cast<BlockTool>((flags & block_tool_mask) >> block_tool_shift);
}

constexpr std::uint32_t with_block_tool(std::uint32_t flags, BlockTool tool) noexcept {
    return (flags & ~block_tool_mask) | (static_cast<std::uint32_t>(tool) << block_tool_shift);
}

constexpr BlockMenu block_menu_of(std::uint32_t flags) noexcept {
    return static_cast<BlockMenu>((flags & block_menu_mask) >> block_menu_shift);
}

constexpr std::uint32_t with_block_menu(std::uint32_t flags, BlockMenu menu) noexcept {
    return (flags & ~block_menu_mask) | (static_cast<std::uint32_t>(menu) << block_menu_shift);
}

constexpr BlockPick block_pick_of(std::uint32_t flags) noexcept {
    return BlockPick{(flags >> block_pick_shift) & block_pick_cell_mask,
                     (flags >> (block_pick_shift + block_pick_bits)) & block_pick_cell_mask};
}

constexpr std::uint32_t with_block_pick(std::uint32_t flags, BlockPick pick) noexcept {
    return (flags & ~block_pick_mask) | ((pick.x & block_pick_cell_mask) << block_pick_shift) |
           ((pick.y & block_pick_cell_mask) << (block_pick_shift + block_pick_bits));
}

inline constexpr std::uint32_t block_default_flags =
    with_block_menu(with_block_tool(0U, BlockTool::wood_wall), BlockMenu::walls);
inline constexpr std::uint32_t block_history_depth = 600;

void draw_block_hud(const studio::HudContext& context);
void map_block_input(const studio::ViewportInput& input, const sim::SceneState& state,
                     std::vector<sim::ComponentEdit>& edits);
std::uint32_t map_block_flags(const studio::ViewportInput& input, std::uint32_t flags);
void draw_block_overlay(const studio::OverlayContext& context, render::DebugOverlay& overlay);
bool block_claims_press(const sim::SceneState& state, float world_x, float world_y);
std::uint32_t map_block_state_flags(const studio::ViewportInput& input, const sim::SceneState& state,
                                    std::uint32_t flags);
const studio::SceneHooks& last_block_hooks() noexcept;

}
