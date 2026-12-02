#pragma once

#include <memory>

#include "strata/sim/workload.h"

namespace strata::baseline {

std::unique_ptr<sim::Workload> create_workload(sim::Architecture architecture, sim::WorkloadId id,
                                               const sim::WorkloadConfig& config);

}
