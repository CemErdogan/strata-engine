#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "strata/ecs/reflection.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/world.h"

namespace strata::studio {

struct ScheduleSystemView {
    std::uint32_t index = 0;
    std::string name;
    std::uint32_t stage = 0;
    std::uint32_t row = 0;
    std::vector<std::string> component_reads;
    std::vector<std::string> component_writes;
    std::vector<std::string> resource_reads;
    std::vector<std::string> resource_writes;
    bool records_commands = false;
};

struct ScheduleConflictView {
    std::uint32_t earlier = 0;
    std::uint32_t later = 0;
    std::vector<std::string> components;
    std::vector<std::string> resources;
    bool forces_stage = false;
};

struct ScheduleView {
    std::vector<ScheduleSystemView> systems;
    std::vector<std::vector<std::uint32_t>> stages;
    std::vector<ScheduleConflictView> conflicts;
};

ScheduleView build_schedule_view(const ecs::Scheduler& scheduler, const ecs::World& world,
                                 const ecs::ReflectionTable* reflection);

std::string short_type_name(std::string_view qualified);

}
