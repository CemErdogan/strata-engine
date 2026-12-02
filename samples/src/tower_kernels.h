#pragma once

#include <cstdint>

#include "strata/core/pcg32.h"
#include "strata/samples/rubble_towers.h"
#include "strata/sim/workload_random.h"

namespace strata::samples::towers {

inline constexpr std::uint32_t scripted_aim_system = 0xff06U;
inline constexpr float first_pass_low = 0.12F;
inline constexpr float first_pass_high = 0.32F;
inline constexpr float second_pass_low = 0.45F;
inline constexpr float second_pass_high = 0.70F;

struct ShotTarget {
    float x = 0.0F;
    float y = 0.0F;
    bool lob = false;
};

constexpr bool scripted_shot_due(const TowerPlan& plan, std::uint64_t tick, std::uint32_t shots_fired) noexcept {
    if (plan.scripted == 0 || shots_fired >= plan.scripted_shots || tick < scripted_first_tick) {
        return false;
    }
    return (tick - scripted_first_tick) % scripted_interval_ticks == 0 &&
           (tick - scripted_first_tick) / scripted_interval_ticks == shots_fired;
}

inline ShotTarget scripted_target(const TowerPlan& plan, std::uint64_t seed, std::uint32_t shot) noexcept {
    const std::uint32_t tower = shot % plan.tower_count;
    const bool second_pass = shot >= plan.tower_count;
    const TowerInfo& info = plan.towers[tower];
    core::Pcg32 random = sim::workload_stream(seed, shot, scripted_aim_system, tower);
    const float fraction = second_pass ? random.next_float_range(second_pass_low, second_pass_high)
                                       : random.next_float_range(first_pass_low, first_pass_high);
    const float step_x = 2.0F * info.half + plan.column_gap;
    ShotTarget target;
    target.x = info.first_x + 0.5F * step_x;
    target.y = plan.ground_top - fraction * info.height;
    target.lob = false;
    return target;
}

}
