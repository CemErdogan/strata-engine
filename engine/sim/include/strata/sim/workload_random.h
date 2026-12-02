#pragma once

#include <cstdint>

#include "strata/core/integer_mix.h"
#include "strata/core/pcg32.h"

namespace strata::sim {

inline constexpr std::uint32_t workload_setup_system = 0xffffU;

constexpr core::Pcg32 workload_stream(std::uint64_t seed, std::uint64_t tick, std::uint32_t system,
                                      std::uint32_t logical_id) noexcept {
    return core::Pcg32::for_entity(core::combine64(seed, tick), system, logical_id);
}

}
