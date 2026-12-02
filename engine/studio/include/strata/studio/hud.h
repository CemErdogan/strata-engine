#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "strata/studio/scene_hooks.h"

namespace strata::studio {

struct HudColor {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;
    float a = 1.0F;
};

struct HudPaint {
    HudColor background{0.05F, 0.07F, 0.10F, 0.72F};
    HudColor border{1.0F, 1.0F, 1.0F, 0.14F};
    HudColor accent{0.35F, 0.85F, 0.75F, 1.0F};
    HudColor text{0.94F, 0.96F, 0.98F, 1.0F};
    HudColor muted{0.62F, 0.68F, 0.74F, 1.0F};
    float rounding = 0.0F;
    float padding = 12.0F;
};

struct HudPlacement {
    float pivot_x = 0.0F;
    float pivot_y = 0.0F;
    float margin = 12.0F;
    float offset_y = 0.0F;
    float width = 0.0F;
};

bool hud_begin_card(const ScreenRect& viewport, const char* id, const HudPlacement& placement, const HudPaint& paint);
void hud_end_card();
void hud_title(const HudPaint& paint, const char* text);
void hud_value_row(const HudPaint& paint, const char* label, const char* value);
void hud_meter(const HudPaint& paint, const char* label, float fraction, const char* value_text);
void hud_text(const HudPaint& paint, const char* text);
void hud_tinted_row(const HudPaint& paint, const char* label, const char* value, const HudColor& tint);
void hud_swatch_row(const HudPaint& paint, const HudColor& swatch, bool square, const char* label, const char* value);
bool hud_slider_u32(const HudPaint& paint, const char* label, std::uint32_t* value, std::uint32_t minimum,
                    std::uint32_t maximum, const char* format);
bool hud_slider_percent(const HudPaint& paint, const char* label, double* fraction, double maximum_fraction);
bool hud_toggle(const HudPaint& paint, const char* label, bool* value);

struct HudButton {
    bool selected = false;
    bool enabled = true;
    float width = 0.0F;
    bool same_line = false;
};

bool hud_button(const HudPaint& paint, const char* label, const HudButton& button, ScreenRect* rect);
void hud_bars(const HudPaint& paint, const char* label, const std::uint8_t* values, std::size_t count, float full_scale,
              const HudColor& tint);
void hud_label_at(ScreenPoint position, const char* text, const HudColor& color, float pivot_x, float scale);

enum class HudFont : std::uint8_t { body, headline, small };

enum class HudGlyph : std::uint8_t { circle, square, diamond, dart, ellipse, chevron };

struct HudChip {
    bool filled = false;
    bool same_line = false;
};

struct HudHintBar {
    float pivot_y = 1.0F;
    float margin = 10.0F;
    float scrim_alpha = 0.55F;
};

void hud_spacer(float height);
void hud_push_font(HudFont font);
void hud_pop_font();
void hud_headline(const HudPaint& paint, const char* text);
void hud_caption(const HudPaint& paint, const char* text);
void hud_small_row(const HudPaint& paint, const char* label, const char* value);
void hud_right_text(const HudColor& color, const char* text);
void hud_legend_row(const HudPaint& paint, const HudColor& swatch, HudGlyph glyph, const char* label, const char* value);
void hud_chip(const HudPaint& paint, const char* text, const HudColor& tint, const HudChip& chip);
void hud_right_chip(const HudPaint& paint, const char* text, const HudColor& tint, const HudChip& chip);
void hud_hint_bar(const ScreenRect& viewport, const HudPaint& paint, std::span<const HookBinding> hints,
                  const HudHintBar& bar);

}
