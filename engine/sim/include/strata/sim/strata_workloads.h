#pragma once

#include <memory>

#include "strata/sim/workload.h"

namespace strata::sim {

std::unique_ptr<Workload> make_strata_workload(WorkloadId id, const WorkloadConfig& config);

}
