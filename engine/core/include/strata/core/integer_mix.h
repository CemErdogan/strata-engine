#pragma once

#include <cstdint>

namespace strata::core {

constexpr std::uint64_t mix64(std::uint64_t value) noexcept {
    value ^= value >> 30U;
    value *= 0xbf58476d1ce4e5b9ULL;
    value ^= value >> 27U;
    value *= 0x94d049bb133111ebULL;
    value ^= value >> 31U;
    return value;
}

constexpr std::uint64_t splitmix64_step(std::uint64_t state) noexcept {
    return state + 0x9e3779b97f4a7c15ULL;
}

constexpr std::uint64_t combine64(std::uint64_t seed, std::uint64_t value) noexcept {
    return mix64(splitmix64_step(seed) ^ mix64(value));
}

}
