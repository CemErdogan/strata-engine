#include "strata/samples_ui/arena_hooks.h"

#include "strata/samples_ui/palette_tint.h"
#include "strata/sim/arena_scene.h"
#include "strata/studio/hud.h"

namespace strata::samples_ui {
namespace {

constexpr float note_margin_pixels = 10.0F;
constexpr const char* first_line =
    "Rollback test: both players follow a scripted random input stream so predictions fail often.";
constexpr const char* second_line =
    "In a Network Simulator session each rollback is marked with a pink outline.";

constexpr studio::HudPaint note_paint{
    studio::HudColor{0.0F, 0.0F, 0.0F, 0.0F},
    studio::HudColor{0.0F, 0.0F, 0.0F, 0.0F},
    palette_text,
    palette_text,
    palette_muted_text,
    0.0F,
    0.0F,
};

studio::HudPlacement bottom_left() noexcept {
    studio::HudPlacement placement;
    placement.pivot_x = 0.0F;
    placement.pivot_y = 1.0F;
    placement.margin = note_margin_pixels;
    return placement;
}

studio::ScreenRect floor_on_screen(const studio::HudContext& context) noexcept {
    if (context.scene == nullptr) {
        return context.viewport;
    }
    const studio::ScreenPoint low = studio::world_to_screen(context, 0.0F, 0.0F);
    const sim::WorldExtent extent = context.scene->extent;
    const studio::ScreenPoint high = studio::world_to_screen(context, extent.width, extent.height);
    return studio::ScreenRect{low.x, low.y, high.x - low.x, high.y - low.y};
}

}

void draw_arena_hud(const studio::HudContext& context) {
    if (studio::hud_begin_card(floor_on_screen(context), "arena_note", bottom_left(), note_paint)) {
        studio::hud_text(note_paint, first_line);
        studio::hud_text(note_paint, second_line);
    }
    studio::hud_end_card();
}

const studio::SceneHooks& arena_hooks() noexcept {
    static const studio::SceneHooks hooks = [] {
        studio::SceneHooks result;
        result.scene = "arena";
        result.draw_hud = &draw_arena_hud;
        result.hides_world_grid = true;
        result.player_entity = &sim::arena::avatar_entity;
        return result;
    }();
    return hooks;
}

}
