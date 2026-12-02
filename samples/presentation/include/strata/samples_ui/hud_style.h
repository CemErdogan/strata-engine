#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "strata/studio/hud.h"

namespace strata::samples_ui {

enum class HudCorner : std::uint8_t { top_left, top_right, bottom_left, bottom_right, top_center, bottom_center };

struct HudCardSpec {
    HudCorner corner = HudCorner::top_left;
    float width = 0.0F;
    float stack_offset = 0.0F;
    float background_alpha = 0.0F;
    bool quiet = false;
};

const studio::HudPaint& hud_paint() noexcept;

bool begin_hud_card(const studio::HudContext& context, const char* id, const HudCardSpec& spec = {});
void end_hud_card();
void hud_title(const char* text);
void hud_text(const char* text);
void hud_value_row(const char* label, const char* value);
void hud_tinted_row(const char* label, const char* value, const studio::HudColor& tint);
void hud_swatch_row(const studio::HudColor& swatch, bool square, const char* label, const char* value);
void hud_meter(const char* label, float fraction, const char* value_text);
bool hud_slider_u32(const char* label, std::uint32_t* value, std::uint32_t minimum, std::uint32_t maximum,
                    const char* format);
bool hud_slider_percent(const char* label, double* fraction, double maximum_fraction);
bool hud_toggle(const char* label, bool* value);
bool hud_button(const studio::HudContext& context, std::string_view id, const char* label,
                const studio::HudButton& button = {});
void hud_bars(const char* label, const std::uint8_t* values, std::size_t count, float full_scale,
              const studio::HudColor& tint);
void hud_spacer(float height);
void hud_headline(const char* text);
void hud_caption(const char* text);
void hud_small_row(const char* label, const char* value);
void hud_legend_row(const studio::HudColor& swatch, studio::HudGlyph glyph, const char* label, const char* value);
void hud_chip(const char* text, const studio::HudColor& tint, const studio::HudChip& chip = {});
void hud_right_chip(const char* text, const studio::HudColor& tint, const studio::HudChip& chip = {});
void hud_hint_bar(const studio::HudContext& context, std::span<const studio::HookBinding> hints,
                  const studio::HudHintBar& bar = {});
studio::HudColor hud_color(std::uint8_t r, std::uint8_t g, std::uint8_t b, float alpha = 1.0F);
void hud_label(const studio::HudContext& context, float world_x, float world_y, const char* text,
               const studio::HudColor& color, float pivot_x, float scale);

}
