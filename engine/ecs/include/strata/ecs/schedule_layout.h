#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "strata/ecs/system_access.h"
#include "strata/ecs/type_mask.h"

namespace strata::ecs {

struct ScheduleStage {
    std::vector<std::uint32_t> systems;

    friend bool operator==(const ScheduleStage&, const ScheduleStage&) = default;
};

struct SystemConflict {
    std::uint32_t earlier = 0;
    std::uint32_t later = 0;
    TypeMask components;
    TypeMask resources;

    friend bool operator==(const SystemConflict&, const SystemConflict&) = default;
};

struct ScheduleLayout {
    std::vector<ScheduleStage> stages;
    std::vector<std::uint32_t> stage_of_system;
    std::vector<SystemConflict> conflicts;

    friend bool operator==(const ScheduleLayout&, const ScheduleLayout&) = default;
};

ScheduleLayout build_schedule_layout(std::span<const SystemAccess> accesses);

}
