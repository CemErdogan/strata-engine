#pragma once

#include "strata/render/frame_target.h"
#include "strata/sim/color8.h"
#include "strata/sim/palette.h"
#include "strata/studio/hud.h"

namespace strata::samples_ui {

inline constexpr float channel_scale = 1.0F / 255.0F;

constexpr studio::HudColor hud_tint(sim::Color8 color) noexcept {
    return studio::HudColor{static_cast<float>(color.r) * channel_scale, static_cast<float>(color.g) * channel_scale,
                            static_cast<float>(color.b) * channel_scale, static_cast<float>(color.a) * channel_scale};
}

constexpr render::Rgba overlay_tint(sim::Color8 color) noexcept {
    return render::Rgba{color.r, color.g, color.b, color.a};
}

inline constexpr studio::HudColor palette_text = hud_tint(sim::palette::text);
inline constexpr studio::HudColor palette_muted_text = hud_tint(sim::palette::shade(sim::palette::text));

}
