#pragma once

#include <algorithm>
#include <cstdint>

#include "strata/sim/color8.h"

namespace strata::sim::palette {

inline constexpr float shade_factor = 0.6F;

inline constexpr Color8 dominant{28, 26, 23, 255};
inline constexpr Color8 floor{39, 37, 33, 255};
inline constexpr Color8 structure_dark{82, 78, 71, 255};
inline constexpr Color8 structure_light{122, 116, 102, 255};
inline constexpr Color8 text{239, 236, 231, 255};
inline constexpr Color8 accent_one{230, 220, 199, 255};
inline constexpr Color8 accent_two{84, 201, 114, 255};
inline constexpr Color8 alert{234, 83, 153, 255};

constexpr Color8 scaled(Color8 color, float factor) noexcept {
    const auto channel = [factor](std::uint8_t value) {
        return static_cast<std::uint8_t>(std::clamp(static_cast<float>(value) * factor, 0.0F, 255.0F) + 0.5F);
    };
    return Color8{channel(color.r), channel(color.g), channel(color.b), color.a};
}

constexpr Color8 shade(Color8 color) noexcept {
    return scaled(color, shade_factor);
}

}
