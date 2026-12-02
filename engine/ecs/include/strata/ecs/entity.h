#pragma once

#include <cstdint>

namespace strata::ecs {

inline constexpr std::uint32_t invalid_entity_index = 0xffffffffU;

struct Entity {
    std::uint32_t index = invalid_entity_index;
    std::uint32_t generation = 0;

    constexpr bool is_null() const noexcept { return index == invalid_entity_index; }
    constexpr std::uint64_t packed() const noexcept {
        return (static_cast<std::uint64_t>(generation) << 32U) | index;
    }

    friend constexpr bool operator==(const Entity&, const Entity&) = default;
};

inline constexpr Entity null_entity{};

}
