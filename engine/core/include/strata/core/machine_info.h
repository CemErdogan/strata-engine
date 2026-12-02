#pragma once

#include <cstdint>
#include <string>

namespace strata::core {

struct MachineInfo {
    std::string model;
    std::string arch;
    std::string os_version;
    std::uint64_t memory_bytes = 0;
    std::uint32_t performance_cores = 0;
    std::uint32_t efficiency_cores = 0;
    std::uint32_t logical_cpus = 0;
};

MachineInfo read_machine_info();

}
