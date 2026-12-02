#include "strata/core/machine_info.h"

#include <sys/sysctl.h>
#include <sys/utsname.h>

#include <cstddef>
#include <vector>

namespace strata::core {
namespace {

std::string sysctl_string(const char* name) {
    std::size_t size = 0;
    if (sysctlbyname(name, nullptr, &size, nullptr, 0) != 0 || size == 0) {
        return {};
    }
    std::vector<char> buffer(size);
    if (sysctlbyname(name, buffer.data(), &size, nullptr, 0) != 0) {
        return {};
    }
    return std::string(buffer.data());
}

std::uint64_t sysctl_unsigned(const char* name) {
    std::uint64_t value = 0;
    std::size_t size = sizeof(value);
    if (sysctlbyname(name, &value, &size, nullptr, 0) != 0) {
        return 0;
    }
    if (size == sizeof(std::uint32_t)) {
        return static_cast<std::uint32_t>(value);
    }
    return value;
}

std::string machine_architecture() {
    utsname names{};
    if (uname(&names) != 0) {
        return {};
    }
    return std::string(names.machine);
}

}

MachineInfo read_machine_info() {
    MachineInfo info;
    info.model = sysctl_string("hw.model");
    info.arch = machine_architecture();
    info.os_version = sysctl_string("kern.osproductversion");
    info.memory_bytes = sysctl_unsigned("hw.memsize");
    info.performance_cores = static_cast<std::uint32_t>(sysctl_unsigned("hw.perflevel0.physicalcpu"));
    info.efficiency_cores = static_cast<std::uint32_t>(sysctl_unsigned("hw.perflevel1.physicalcpu"));
    info.logical_cpus = static_cast<std::uint32_t>(sysctl_unsigned("hw.logicalcpu"));
    return info;
}

}
