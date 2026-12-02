#pragma once

#include <cstdint>

namespace strata::net {

struct NetworkConditions {
    std::uint32_t latency_ms = 0;
    std::uint32_t jitter_ms = 0;
    double loss = 0.0;
    double reorder = 1.0;

    friend bool operator==(const NetworkConditions&, const NetworkConditions&) = default;
};

inline constexpr std::uint32_t max_latency_ms = 10000;
inline constexpr std::uint32_t max_jitter_ms = 10000;

}
