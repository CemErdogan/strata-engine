#pragma once

#include <cstdint>

#include "strata/samples/echo_arena.h"
#include "strata/sim/color8.h"
#include "strata/sim/palette.h"

namespace strata::samples::echo::look {

inline constexpr float court_line_width = 1.0F;
inline constexpr float pillar_cap_inset = 3.0F;
inline constexpr float pillar_cap_shift = 0.8F;

inline constexpr float body_ratio = 0.8F;
inline constexpr float core_fraction = 0.48F;
inline constexpr float nose_distance = 11.5F;
inline constexpr float round_nose_distance = 9.0F;
inline constexpr float nose_half = 4.6F;
inline constexpr float nose_ratio = 0.8F;
inline constexpr float outline_band = 1.2F;
inline constexpr float health_rise = 16.0F;
inline constexpr float health_segment = 5.0F;
inline constexpr float health_gap = 2.0F;
inline constexpr float health_thickness = 2.0F;

inline constexpr float shot_half_length = 5.5F;
inline constexpr float shot_width_ratio = 0.42F;

inline constexpr sim::Color8 wall = sim::palette::structure_dark;
inline constexpr sim::Color8 floor_plate = sim::palette::floor;
inline constexpr sim::Color8 court_line = sim::palette::structure_dark;
inline constexpr sim::Color8 pillar_body = sim::palette::structure_dark;
inline constexpr sim::Color8 pillar_cap = sim::palette::structure_light;
inline constexpr sim::Color8 health_lost = sim::palette::structure_dark;
inline constexpr sim::Color8 struck = sim::palette::alert;

constexpr sim::Color8 with_alpha(sim::Color8 color, std::uint8_t alpha) noexcept {
    return sim::Color8{color.r, color.g, color.b, alpha};
}

constexpr sim::Color8 shaded(sim::Color8 color) noexcept {
    return sim::palette::shade(color);
}

}
