#pragma once

#include <compare>
#include <cstdint>

namespace strata::ecs {

inline constexpr std::uint32_t outside_chunk_iteration = 0xffffffffU;

struct CommandKey {
    std::uint32_t system = 0;
    std::uint32_t loop = outside_chunk_iteration;
    std::uint32_t archetype = outside_chunk_iteration;
    std::uint32_t chunk = outside_chunk_iteration;
    std::uint32_t row = outside_chunk_iteration;

    friend constexpr auto operator<=>(const CommandKey&, const CommandKey&) = default;
};

}
