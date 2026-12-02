#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace strata::jobs {
class ThreadPool;
}

namespace strata::ecs {
class Scheduler;
class World;
}

namespace strata::sim {

enum class Architecture : std::uint8_t { oop, entt, strata };

enum class HeapOrder : std::uint8_t { sequential, shuffled };

enum class Iteration : std::uint8_t { standard, group, fused };

enum class WorkloadId : std::uint8_t { w1_flocking, w2_particles, w4_churn, w3_pile };

std::string_view architecture_name(Architecture architecture) noexcept;
std::optional<Architecture> parse_architecture(std::string_view text) noexcept;
std::string_view heap_order_name(HeapOrder order) noexcept;
std::optional<HeapOrder> parse_heap_order(std::string_view text) noexcept;
std::string_view iteration_name(Architecture architecture, Iteration iteration) noexcept;
std::optional<Iteration> parse_iteration(Architecture architecture, std::string_view text) noexcept;
bool iteration_supported(Architecture architecture, WorkloadId id, Iteration iteration) noexcept;
std::string_view workload_name(WorkloadId id) noexcept;
std::optional<WorkloadId> parse_workload(std::string_view text) noexcept;

struct WorkloadConfig {
    std::uint64_t seed = 1;
    std::uint32_t entity_count = 0;
    std::uint32_t threads = 1;
    jobs::ThreadPool* pool = nullptr;
    std::uint32_t changed_chunk_percent = 100;
    HeapOrder heap_order = HeapOrder::sequential;
    Iteration iteration = Iteration::standard;
};

struct SnapshotTarget {
    ecs::World* world = nullptr;
    ecs::Scheduler* scheduler = nullptr;
};

struct LogicalPosition {
    std::uint32_t logical_id = 0;
    float x = 0.0F;
    float y = 0.0F;
};

struct StorageStats {
    std::size_t entities = 0;
    std::size_t payload_bytes = 0;
    std::size_t reserved_bytes = 0;
    std::size_t container_count = 0;
    double fill_ratio = 0.0;

    double bytes_per_entity() const noexcept {
        return entities == 0 ? 0.0 : static_cast<double>(payload_bytes) / static_cast<double>(entities);
    }
};

class Workload {
public:
    virtual ~Workload() = default;

    virtual void step() = 0;
    virtual std::uint64_t tick() const noexcept = 0;
    virtual std::size_t entity_count() const = 0;
    virtual void export_positions(std::vector<LogicalPosition>& out) const = 0;
    virtual StorageStats storage_stats() const = 0;
    virtual const WorkloadConfig& config() const noexcept = 0;
    virtual WorkloadId id() const noexcept = 0;
    virtual Architecture architecture() const noexcept = 0;
    virtual const ecs::Scheduler* schedule_source() const noexcept { return nullptr; }
    virtual SnapshotTarget snapshot_target() noexcept { return {}; }
    virtual std::optional<std::uint32_t> neighbour_grid_range_count() const noexcept { return std::nullopt; }
};

using WorkloadFactory = std::unique_ptr<Workload> (*)(Architecture, WorkloadId, const WorkloadConfig&);

}
