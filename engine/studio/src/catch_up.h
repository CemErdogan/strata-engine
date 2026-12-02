#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace strata::studio {

inline constexpr std::size_t catch_up_cost_window = 8;
inline constexpr double catch_up_ratio_decay = 0.9;
inline constexpr double slow_motion_display_threshold = 0.9;

struct CatchUpGovernor {
    void record_tick_cost(double milliseconds) noexcept;
    void record_frame(double simulated_seconds, double dropped_seconds) noexcept;
    void reset() noexcept;
    double recent_tick_cost_ms() const noexcept;
    std::uint32_t allowed_ticks(double budget_ms, std::uint32_t hard_limit) const noexcept;
    double speed_ratio() const noexcept;
    bool below_real_time() const noexcept { return speed_ratio() < slow_motion_display_threshold; }

    std::array<double, catch_up_cost_window> costs{};
    std::size_t cost_count = 0;
    std::size_t next_cost = 0;
    double simulated_weight = 0.0;
    double dropped_weight = 0.0;
};

struct TickClock {
    double (*now_ms)(void* context) = nullptr;
    void* context = nullptr;
};

}
