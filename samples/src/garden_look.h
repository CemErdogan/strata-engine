#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "strata/samples/swarm_garden.h"
#include "strata/sim/color8.h"
#include "strata/sim/draw_list.h"

namespace strata::samples::garden::look {

inline constexpr float far_pixels_per_unit = 0.3F;
inline constexpr float near_pixels_per_unit = 0.6F;
inline constexpr float fleck_pixels = 1.5F;
inline constexpr float fleck_alpha = 64.0F;
inline constexpr float fleck_reference_pixels_per_unit = 0.17F;
inline constexpr float fleck_minimum_scale = 0.3F;
inline constexpr float fleck_maximum_scale = 2.2F;
inline constexpr float fleck_full_share_crowding = 0.8F;
inline constexpr float fleck_minimum_share = 0.4F;
inline constexpr std::uint32_t fleck_share_steps = 1024;
inline constexpr float edge_fade_distance = 70.0F;
inline constexpr float edge_fade_floor = 0.12F;
inline constexpr std::uint32_t far_catch_ticks = 20;
inline constexpr float far_resting_alpha = 40.0F;
inline constexpr float density_bin_pixels = 8.0F;
inline constexpr float density_bin_overlap = 2.1F;
inline constexpr float density_saturation = 2.6F;
inline constexpr float density_peak_alpha = 55.0F;
inline constexpr float startle_whitening = 0.55F;

inline constexpr float prey_half_length = 3.1F;
inline constexpr float predator_half_length = 7.0F;
inline constexpr float startle_growth = 0.3F;
inline constexpr float hunter_glow_radius = 11.0F;
inline constexpr float far_hunter_glow_pixels = 1.5F;
inline constexpr float far_hunter_alpha = 80.0F;
inline constexpr std::uint32_t catch_ring_ticks = 36;
inline constexpr float catch_ring_start = 5.0F;
inline constexpr float catch_ring_end = 22.0F;
inline constexpr float catch_ring_band_pixels = 1.5F;

inline constexpr std::uint32_t lattice_per_side = 36;
inline constexpr float lattice_dot_fraction = 0.02F;
inline constexpr std::uint64_t ground_stream = 0x67a2d3;
inline constexpr std::uint64_t ground_revision_salt = 0x9e3779b97f4a7c15ULL;
inline constexpr std::uint32_t moss_bed_count = 22;
inline constexpr float pointer_band_pixels = 1.5F;
inline constexpr float pointer_mark_pixels = 5.0F;

struct SpeciesLook {
    sim::ShapeKind shape = sim::ShapeKind::dart;
    float width_ratio = 0.5F;
};

inline constexpr std::array<SpeciesLook, species_count> species_looks = {{
    SpeciesLook{sim::ShapeKind::dart, 0.52F},
    SpeciesLook{sim::ShapeKind::kite, 0.5F},
    SpeciesLook{sim::ShapeKind::circle, 0.52F},
    SpeciesLook{sim::ShapeKind::chevron, 0.78F},
}};

inline constexpr sim::Color8 ground_plate{12, 19, 22, 255};
inline constexpr sim::Color8 moss_bed{30, 54, 50, 70};
inline constexpr sim::Color8 lattice_dot{30, 47, 50, 255};
inline constexpr sim::Color8 startle_flash{236, 246, 255, 255};
inline constexpr sim::Color8 resting_hunter{122, 78, 72, 255};
inline constexpr sim::Color8 hunter_glow{255, 92, 52, 90};
inline constexpr sim::Color8 catch_ring{255, 196, 150, 255};
inline constexpr sim::Color8 attract_mark{150, 240, 214, 255};
inline constexpr sim::Color8 repel_mark{255, 150, 150, 255};

constexpr std::uint8_t mix_channel(std::uint8_t from, std::uint8_t to, float amount) noexcept {
    const float value = static_cast<float>(from) + (static_cast<float>(to) - static_cast<float>(from)) * amount;
    return static_cast<std::uint8_t>(std::clamp(value, 0.0F, 255.0F) + 0.5F);
}

constexpr sim::Color8 mix(sim::Color8 from, sim::Color8 to, float amount) noexcept {
    return sim::Color8{mix_channel(from.r, to.r, amount), mix_channel(from.g, to.g, amount),
                       mix_channel(from.b, to.b, amount), mix_channel(from.a, to.a, amount)};
}

constexpr sim::Color8 with_alpha(sim::Color8 color, float alpha) noexcept {
    color.a = static_cast<std::uint8_t>(std::clamp(alpha, 0.0F, 255.0F) + 0.5F);
    return color;
}

}
