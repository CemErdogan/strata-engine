#pragma once

#include <cstdint>

#include "strata/sim/color8.h"
#include "strata/sim/palette.h"

namespace strata::samples::towers::look {

inline constexpr float framing_pixels_per_unit = 5.3F;
inline constexpr float mortar_pixels = 0.6F;
inline constexpr float mortar_ceiling = 0.3F;
inline constexpr float mortar_fraction = 0.06F;

inline constexpr float earth_below = 90.0F;
inline constexpr float side_margin = 160.0F;
inline constexpr std::uint64_t backdrop_revision_salt = 0x51ab1e70ef5ULL;

inline constexpr float plinth_half_width = 2.2F;
inline constexpr float barrel_length = 3.4F;
inline constexpr float barrel_thickness = 1.15F;
inline constexpr float projectile_fill_fraction = 0.8F;

inline constexpr sim::Color8 ground = sim::palette::floor;
inline constexpr sim::Color8 side_wall = sim::palette::structure_dark;
inline constexpr sim::Color8 standing = sim::palette::structure_light;
inline constexpr sim::Color8 displaced = sim::palette::structure_dark;
inline constexpr sim::Color8 shot = sim::palette::alert;
inline constexpr sim::Color8 barrel = sim::palette::structure_dark;
inline constexpr sim::Color8 plinth = sim::palette::structure_dark;

constexpr sim::Color8 outline_of(sim::Color8 color) noexcept {
    return sim::palette::shade(color);
}

}
