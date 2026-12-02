#include "strata/ecs/schedule_layout.h"

#include <algorithm>

namespace strata::ecs {

ScheduleLayout build_schedule_layout(std::span<const SystemAccess> accesses) {
    ScheduleLayout layout;
    layout.stage_of_system.reserve(accesses.size());
    for (std::uint32_t later = 0; later < accesses.size(); ++later) {
        std::uint32_t stage = 0;
        for (std::uint32_t earlier = 0; earlier < later; ++earlier) {
            SystemConflict conflict;
            conflict.earlier = earlier;
            conflict.later = later;
            conflict.components = accesses[earlier].conflicting_components(accesses[later]);
            conflict.resources = accesses[earlier].conflicting_resources(accesses[later]);
            if (conflict.components.empty() && conflict.resources.empty()) {
                continue;
            }
            stage = std::max(stage, layout.stage_of_system[earlier] + 1);
            layout.conflicts.push_back(conflict);
        }
        layout.stage_of_system.push_back(stage);
        if (layout.stages.size() <= stage) {
            layout.stages.resize(static_cast<std::size_t>(stage) + 1);
        }
        layout.stages[stage].systems.push_back(later);
    }
    return layout;
}

}
