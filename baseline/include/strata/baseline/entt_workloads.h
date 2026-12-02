#pragma once

#include <memory>

#include "strata/sim/workload.h"

namespace strata::baseline {

std::unique_ptr<sim::Workload> make_entt_workload(sim::WorkloadId id, const sim::WorkloadConfig& config);

}
