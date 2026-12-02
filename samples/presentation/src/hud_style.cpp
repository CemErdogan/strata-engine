#include "strata/samples_ui/hud_style.h"

#include "strata/samples_ui/palette_tint.h"

namespace strata::samples_ui {
namespace {

constexpr float card_background_alpha = 0.72F;

constexpr studio::HudColor faded(studio::HudColor color, float alpha) noexcept {
    return studio::HudColor{color.r, color.g, color.b, alpha};
}

constexpr studio::HudPaint paint{
    faded(hud_tint(sim::palette::floor), card_background_alpha),
    hud_tint(sim::palette::structure_dark),
    hud_tint(sim::palette::accent_one),
    palette_text,
    palette_muted_text,
    0.0F,
    14.0F,
};

constexpr float quiet_background_alpha = 0.58F;

studio::HudPlacement placement_for(const HudCardSpec& spec) noexcept {
    studio::HudPlacement placement;
    const bool right = spec.corner == HudCorner::top_right || spec.corner == HudCorner::bottom_right;
    const bool center = spec.corner == HudCorner::top_center || spec.corner == HudCorner::bottom_center;
    const bool bottom = spec.corner == HudCorner::bottom_left || spec.corner == HudCorner::bottom_right ||
                        spec.corner == HudCorner::bottom_center;
    placement.pivot_x = center ? 0.5F : (right ? 1.0F : 0.0F);
    placement.pivot_y = bottom ? 1.0F : 0.0F;
    placement.offset_y = bottom ? -spec.stack_offset : spec.stack_offset;
    placement.width = spec.width;
    return placement;
}

}

const studio::HudPaint& hud_paint() noexcept {
    return paint;
}

bool begin_hud_card(const studio::HudContext& context, const char* id, const HudCardSpec& spec) {
    studio::HudPaint card_paint = paint;
    if (spec.quiet) {
        card_paint.border.a = 0.0F;
        card_paint.background.a = quiet_background_alpha;
    }
    if (spec.background_alpha > 0.0F) {
        card_paint.background.a = spec.background_alpha;
    }
    return studio::hud_begin_card(context.viewport, id, placement_for(spec), card_paint);
}

void end_hud_card() {
    studio::hud_end_card();
}

void hud_title(const char* text) {
    studio::hud_title(paint, text);
}

void hud_text(const char* text) {
    studio::hud_text(paint, text);
}

void hud_value_row(const char* label, const char* value) {
    studio::hud_value_row(paint, label, value);
}

void hud_tinted_row(const char* label, const char* value, const studio::HudColor& tint) {
    studio::hud_tinted_row(paint, label, value, tint);
}

void hud_swatch_row(const studio::HudColor& swatch, bool square, const char* label, const char* value) {
    studio::hud_swatch_row(paint, swatch, square, label, value);
}

void hud_meter(const char* label, float fraction, const char* value_text) {
    studio::hud_meter(paint, label, fraction, value_text);
}

bool hud_slider_u32(const char* label, std::uint32_t* value, std::uint32_t minimum, std::uint32_t maximum,
                    const char* format) {
    return studio::hud_slider_u32(paint, label, value, minimum, maximum, format);
}

bool hud_slider_percent(const char* label, double* fraction, double maximum_fraction) {
    return studio::hud_slider_percent(paint, label, fraction, maximum_fraction);
}

bool hud_toggle(const char* label, bool* value) {
    return studio::hud_toggle(paint, label, value);
}

bool hud_button(const studio::HudContext& context, std::string_view id, const char* label,
                const studio::HudButton& button) {
    studio::ScreenRect rect;
    const bool pressed = studio::hud_button(paint, label, button, &rect);
    if (context.output != nullptr) {
        context.output->regions.push_back(studio::HudRegion{id, rect, button.enabled});
    }
    return pressed;
}

void hud_bars(const char* label, const std::uint8_t* values, std::size_t count, float full_scale,
              const studio::HudColor& tint) {
    studio::hud_bars(paint, label, values, count, full_scale, tint);
}

void hud_spacer(float height) {
    studio::hud_spacer(height);
}

void hud_headline(const char* text) {
    studio::hud_headline(paint, text);
}

void hud_caption(const char* text) {
    studio::hud_caption(paint, text);
}

void hud_small_row(const char* label, const char* value) {
    studio::hud_small_row(paint, label, value);
}

void hud_legend_row(const studio::HudColor& swatch, studio::HudGlyph glyph, const char* label, const char* value) {
    studio::hud_legend_row(paint, swatch, glyph, label, value);
}

void hud_chip(const char* text, const studio::HudColor& tint, const studio::HudChip& chip) {
    studio::hud_chip(paint, text, tint, chip);
}

void hud_right_chip(const char* text, const studio::HudColor& tint, const studio::HudChip& chip) {
    studio::hud_right_chip(paint, text, tint, chip);
}

void hud_hint_bar(const studio::HudContext& context, std::span<const studio::HookBinding> hints,
                  const studio::HudHintBar& bar) {
    studio::hud_hint_bar(context.viewport, paint, hints, bar);
}

studio::HudColor hud_color(std::uint8_t r, std::uint8_t g, std::uint8_t b, float alpha) {
    return studio::HudColor{static_cast<float>(r) / 255.0F, static_cast<float>(g) / 255.0F,
                            static_cast<float>(b) / 255.0F, alpha};
}

void hud_label(const studio::HudContext& context, float world_x, float world_y, const char* text,
               const studio::HudColor& color, float pivot_x, float scale) {
    studio::hud_label_at(studio::world_to_screen(context, world_x, world_y), text, color, pivot_x, scale);
}

}
