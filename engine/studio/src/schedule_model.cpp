#include "schedule_model.h"

#include <string_view>
#include <utility>

namespace strata::studio {
namespace {

std::vector<std::string> component_names(const ecs::TypeMask& mask, const ecs::World& world,
                                         const ecs::ReflectionTable* reflection) {
    std::vector<std::string> names;
    for (std::uint32_t id = 0; id < world.components().count(); ++id) {
        if (!mask.test(id)) {
            continue;
        }
        const ecs::ComponentReflection* entry = reflection != nullptr ? reflection->find(id) : nullptr;
        names.push_back(entry != nullptr ? std::string(entry->name)
                                         : short_type_name(world.components().info(id).key.name));
    }
    return names;
}

std::vector<std::string> resource_names(const ecs::TypeMask& mask, const ecs::World& world) {
    std::vector<std::string> names;
    const ecs::TypeRegistry& registry = world.resources().registry();
    for (std::uint32_t id = 0; id < registry.count(); ++id) {
        if (mask.test(id)) {
            names.push_back(short_type_name(registry.info(id).key.name));
        }
    }
    return names;
}

}

std::string short_type_name(std::string_view qualified) {
    const std::size_t separator = qualified.rfind("::");
    return std::string(separator == std::string_view::npos ? qualified : qualified.substr(separator + 2));
}

ScheduleView build_schedule_view(const ecs::Scheduler& scheduler, const ecs::World& world,
                                 const ecs::ReflectionTable* reflection) {
    const ecs::ScheduleLayout& layout = scheduler.layout();
    ScheduleView view;
    view.stages.reserve(layout.stages.size());
    for (const ecs::ScheduleStage& stage : layout.stages) {
        view.stages.push_back(stage.systems);
    }
    view.systems.resize(scheduler.system_count());
    for (std::uint32_t index = 0; index < scheduler.system_count(); ++index) {
        const ecs::SystemInfo& info = scheduler.system(index);
        ScheduleSystemView& entry = view.systems[index];
        entry.index = index;
        entry.name = info.name;
        entry.stage = layout.stage_of_system[index];
        entry.component_reads = component_names(info.access.component_reads, world, reflection);
        entry.component_writes = component_names(info.access.component_writes, world, reflection);
        entry.resource_reads = resource_names(info.access.resource_reads, world);
        entry.resource_writes = resource_names(info.access.resource_writes, world);
        entry.records_commands = info.access.records_commands;
    }
    for (std::uint32_t stage = 0; stage < view.stages.size(); ++stage) {
        for (std::uint32_t row = 0; row < view.stages[stage].size(); ++row) {
            view.systems[view.stages[stage][row]].row = row;
        }
    }
    view.conflicts.reserve(layout.conflicts.size());
    for (const ecs::SystemConflict& conflict : layout.conflicts) {
        ScheduleConflictView entry;
        entry.earlier = conflict.earlier;
        entry.later = conflict.later;
        entry.components = component_names(conflict.components, world, reflection);
        entry.resources = resource_names(conflict.resources, world);
        entry.forces_stage = layout.stage_of_system[conflict.later] == layout.stage_of_system[conflict.earlier] + 1;
        view.conflicts.push_back(std::move(entry));
    }
    return view;
}

}
