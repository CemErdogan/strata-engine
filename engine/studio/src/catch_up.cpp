#include "catch_up.h"

#include <algorithm>

namespace strata::studio {

void CatchUpGovernor::record_tick_cost(double milliseconds) noexcept {
    costs[next_cost] = milliseconds;
    next_cost = (next_cost + 1) % catch_up_cost_window;
    cost_count = std::min(cost_count + 1, catch_up_cost_window);
}

void CatchUpGovernor::record_frame(double simulated_seconds, double dropped_seconds) noexcept {
    simulated_weight = simulated_weight * catch_up_ratio_decay + simulated_seconds;
    dropped_weight = dropped_weight * catch_up_ratio_decay + dropped_seconds;
}

void CatchUpGovernor::reset() noexcept {
    *this = CatchUpGovernor{};
}

double CatchUpGovernor::recent_tick_cost_ms() const noexcept {
    if (cost_count == 0) {
        return 0.0;
    }
    std::array<double, catch_up_cost_window> sorted{};
    std::copy_n(costs.begin(), cost_count, sorted.begin());
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(cost_count));
    return sorted[cost_count / 2];
}

std::uint32_t CatchUpGovernor::allowed_ticks(double budget_ms, std::uint32_t hard_limit) const noexcept {
    const double cost = recent_tick_cost_ms();
    if (cost_count == 0 || !(cost > 0.0)) {
        return std::max(hard_limit, 1U);
    }
    const double fitting = budget_ms / cost;
    if (fitting >= static_cast<double>(hard_limit)) {
        return std::max(hard_limit, 1U);
    }
    return std::max(static_cast<std::uint32_t>(fitting), 1U);
}

double CatchUpGovernor::speed_ratio() const noexcept {
    const double total = simulated_weight + dropped_weight;
    if (!(total > 0.0)) {
        return 1.0;
    }
    return simulated_weight / total;
}

}
