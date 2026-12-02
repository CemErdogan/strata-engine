#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "strata/samples/last_block.h"
#include "strata/sim/color8.h"
#include "strata/sim/draw_list.h"

namespace strata::samples::block::look {

inline constexpr sim::Color8 asphalt{13, 16, 24, 255};
inline constexpr sim::Color8 city_rim{9, 11, 17, 255};
inline constexpr sim::Color8 rim_edge{34, 40, 56, 255};
inline constexpr sim::Color8 plaza_paving{24, 29, 41, 255};
inline constexpr sim::Color8 plaza_ring{36, 43, 60, 255};
inline constexpr sim::Color8 building_shadow{5, 6, 10, 255};
inline constexpr sim::Color8 building_wall{23, 28, 40, 255};
inline constexpr sim::Color8 roof_low{30, 36, 51, 255};
inline constexpr sim::Color8 roof_high{45, 53, 73, 255};
inline constexpr sim::Color8 roof_box{30, 35, 49, 255};
inline constexpr sim::Color8 roof_box_lit{58, 67, 90, 255};
inline constexpr sim::Color8 gate_yard{36, 20, 27, 255};
inline constexpr sim::Color8 gate_mouth{226, 64, 70, 255};
inline constexpr sim::Color8 spawn_floor{38, 20, 28, 255};
inline constexpr sim::Color8 spawn_ring{240, 82, 84, 255};

inline constexpr sim::Color8 core_whole{196, 255, 240, 255};
inline constexpr sim::Color8 core_failing{120, 150, 255, 255};
inline constexpr sim::Color8 core_pad{12, 16, 23, 255};
inline constexpr sim::Color8 core_dial_lost{70, 28, 34, 255};
inline constexpr sim::Color8 core_heart{255, 255, 255, 255};

inline constexpr sim::Color8 wall_outline{10, 9, 10, 255};
inline constexpr sim::Color8 wall_charred{44, 34, 32, 255};
inline constexpr sim::Color8 wall_crack{16, 12, 12, 255};

inline constexpr sim::Color8 unit_pad{9, 13, 20, 255};
inline constexpr sim::Color8 unit_hurt{255, 80, 70, 255};
inline constexpr sim::Color8 muzzle_streak{255, 244, 214, 255};
inline constexpr sim::Color8 rocket_body{255, 244, 228, 255};
inline constexpr sim::Color8 rocket_flame{255, 150, 70, 255};
inline constexpr sim::Color8 blast_ring{255, 214, 160, 255};

inline constexpr float shadow_low = 0.5F;
inline constexpr float shadow_high = 2.2F;
inline constexpr float roof_inset = 0.8F;
inline constexpr std::uint32_t roof_box_min_cells = 5;
inline constexpr float rim_edge_width = 0.6F;
inline constexpr float gate_mouth_depth = 0.45F;

inline constexpr float core_pad_half = 5.0F;
inline constexpr std::uint32_t core_dial_segments = 30;
inline constexpr float core_dial_radius = 7.2F;
inline constexpr float core_dial_length = 1.7F;
inline constexpr float core_dial_thickness = 0.75F;
inline constexpr float core_diamond_half = 3.4F;
inline constexpr float core_diamond_minimum = 0.3F;
inline constexpr float core_heart_fraction = 0.38F;
inline constexpr float core_pulse_below = 0.34F;
inline constexpr float core_pulse_rate = 0.21F;
inline constexpr float core_hit_ring = 10.5F;

inline constexpr float wall_inset = 0.35F;
inline constexpr float wall_seam_thickness = 0.28F;

inline constexpr float unit_pad_half = 2.3F;
inline constexpr float unit_ring_band = 0.38F;
inline constexpr float gunner_half = 1.85F;
inline constexpr float gunner_width = 0.86F;
inline constexpr float rocketeer_half = 2.05F;
inline constexpr float rocketeer_width = 0.56F;
inline constexpr float muzzle_reach = 1.9F;
inline constexpr float streak_thickness = 0.32F;
inline constexpr std::uint32_t bloom_ticks = 22;
inline constexpr std::uint32_t travel_dots = 5;
inline constexpr float travel_dot_half = 0.28F;

inline constexpr float rocket_half = 1.15F;
inline constexpr float rocket_width = 0.46F;
inline constexpr float rocket_trail = 6.0F;
inline constexpr float rocket_trail_thickness = 0.55F;
inline constexpr float reticle_radius = 2.6F;
inline constexpr float reticle_band = 0.22F;


struct WalkerLook {
    sim::ShapeKind shape = sim::ShapeKind::dart;
    float length_scale = 1.0F;
    float width_ratio = 0.5F;
};

inline constexpr std::array<WalkerLook, walker_kind_count> walker_looks = {{
    WalkerLook{sim::ShapeKind::dart, 1.75F, 0.58F},
    WalkerLook{sim::ShapeKind::kite, 2.1F, 0.4F},
    WalkerLook{sim::ShapeKind::chevron, 1.45F, 0.95F},
}};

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

constexpr sim::Color8 going_around(sim::Color8 color) noexcept {
    const auto lift = [](std::uint8_t channel) {
        return static_cast<std::uint8_t>(channel + (255 - channel) * 3 / 5);
    };
    return sim::Color8{lift(color.r), lift(color.g), lift(color.b), color.a};
}

}
