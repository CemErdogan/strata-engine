#include "strata/sim/workload.h"

#include <array>
#include <utility>

namespace strata::sim {
namespace {

constexpr std::array<std::pair<Architecture, std::string_view>, 3> architecture_names = {{
    {Architecture::oop, "oop"},
    {Architecture::entt, "entt"},
    {Architecture::strata, "strata"},
}};

constexpr std::array<std::pair<HeapOrder, std::string_view>, 2> heap_order_names = {{
    {HeapOrder::sequential, "sequential"},
    {HeapOrder::shuffled, "shuffled"},
}};

struct IterationEntry {
    Architecture architecture;
    Iteration iteration;
    std::string_view name;
};

constexpr std::array<IterationEntry, 5> iteration_names = {{
    {Architecture::oop, Iteration::standard, "object"},
    {Architecture::entt, Iteration::standard, "view"},
    {Architecture::entt, Iteration::group, "group"},
    {Architecture::strata, Iteration::standard, "split"},
    {Architecture::strata, Iteration::fused, "fused"},
}};

constexpr std::array<std::pair<WorkloadId, std::string_view>, 4> workload_names = {{
    {WorkloadId::w1_flocking, "W1"},
    {WorkloadId::w2_particles, "W2"},
    {WorkloadId::w3_pile, "W3"},
    {WorkloadId::w4_churn, "W4"},
}};

}

std::string_view architecture_name(Architecture architecture) noexcept {
    for (const auto& [value, name] : architecture_names) {
        if (value == architecture) {
            return name;
        }
    }
    return "unknown";
}

std::optional<Architecture> parse_architecture(std::string_view text) noexcept {
    for (const auto& [value, name] : architecture_names) {
        if (name == text) {
            return value;
        }
    }
    return std::nullopt;
}

std::string_view heap_order_name(HeapOrder order) noexcept {
    for (const auto& [value, name] : heap_order_names) {
        if (value == order) {
            return name;
        }
    }
    return "unknown";
}

std::optional<HeapOrder> parse_heap_order(std::string_view text) noexcept {
    for (const auto& [value, name] : heap_order_names) {
        if (name == text) {
            return value;
        }
    }
    return std::nullopt;
}

std::string_view iteration_name(Architecture architecture, Iteration iteration) noexcept {
    for (const IterationEntry& entry : iteration_names) {
        if (entry.architecture == architecture && entry.iteration == iteration) {
            return entry.name;
        }
    }
    return "unknown";
}

std::optional<Iteration> parse_iteration(Architecture architecture, std::string_view text) noexcept {
    for (const IterationEntry& entry : iteration_names) {
        if (entry.architecture == architecture && entry.name == text) {
            return entry.iteration;
        }
    }
    return std::nullopt;
}

bool iteration_supported(Architecture architecture, WorkloadId id, Iteration iteration) noexcept {
    if (iteration == Iteration::standard) {
        return true;
    }
    if (id != WorkloadId::w2_particles) {
        return false;
    }
    return (architecture == Architecture::entt && iteration == Iteration::group) ||
           (architecture == Architecture::strata && iteration == Iteration::fused);
}

std::string_view workload_name(WorkloadId id) noexcept {
    for (const auto& [value, name] : workload_names) {
        if (value == id) {
            return name;
        }
    }
    return "unknown";
}

std::optional<WorkloadId> parse_workload(std::string_view text) noexcept {
    for (const auto& [value, name] : workload_names) {
        if (name == text) {
            return value;
        }
    }
    return std::nullopt;
}

}
