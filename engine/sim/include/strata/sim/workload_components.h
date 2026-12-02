#pragma once

#include <cstdint>

namespace strata::sim::workloads {

inline constexpr float tick_seconds = 1.0F / 60.0F;
inline constexpr float two_pi = 6.2831855F;

struct Position {
    float x = 0.0F;
    float y = 0.0F;
};

struct Velocity {
    float x = 0.0F;
    float y = 0.0F;
};

struct LogicalId {
    std::uint32_t value = 0;
};

struct Drag {
    float factor = 1.0F;
};

struct Spin {
    float angle = 0.0F;
    float rate = 0.0F;
};

struct Heat {
    float value = 0.0F;
};

struct Lifetime {
    std::uint32_t remaining_ticks = 0;
    std::uint32_t total_ticks = 0;
};

struct Burning {
    std::uint32_t remaining_ticks = 0;
};

struct Marked {};

struct Dormant {};

inline constexpr std::uint32_t all_chunks_changed_percent = 100;

constexpr bool starts_dormant(std::uint32_t logical_id, std::uint32_t changed_percent) noexcept {
    return changed_percent < all_chunks_changed_percent && logical_id % all_chunks_changed_percent >= changed_percent;
}

struct GridStamp {
    std::uint64_t tick = 0;
};

struct ChurnCounters {
    std::uint32_t next_logical_id = 0;
};

}
