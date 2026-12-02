#include "strata/baseline/workload_factory.h"

#include "strata/baseline/entt_workloads.h"
#include "strata/baseline/oop_workloads.h"
#include "strata/sim/strata_workloads.h"

namespace strata::baseline {

std::unique_ptr<sim::Workload> create_workload(sim::Architecture architecture, sim::WorkloadId id,
                                               const sim::WorkloadConfig& config) {
    switch (architecture) {
    case sim::Architecture::oop:
        return make_oop_workload(id, config);
    case sim::Architecture::entt:
        return make_entt_workload(id, config);
    case sim::Architecture::strata:
        return sim::make_strata_workload(id, config);
    }
    return nullptr;
}

}
