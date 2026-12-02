#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/world.h"
#include "strata/sim/flock_kernels.h"
#include "strata/sim/workload_components.h"

namespace strata::sim {

struct FlockingFrame {
    explicit FlockingFrame(const workloads::flock::Settings& settings) : snapshot(settings) {}

    FlockingFrame(const FlockingFrame&) = delete;
    FlockingFrame& operator=(const FlockingFrame&) = delete;

    workloads::flock::Snapshot snapshot;
    std::vector<std::vector<std::uint32_t>> chunk_base;
    std::atomic<std::uint32_t> completion_cursor{0};
};

void register_flocking_types(ecs::World& world, const workloads::flock::Settings& settings);
void create_flock(ecs::World& world, std::uint64_t seed, std::uint32_t count,
                  const workloads::flock::Settings& settings,
                  std::uint32_t changed_chunk_percent = workloads::all_chunks_changed_percent);
void add_flocking_systems(ecs::World& world, ecs::Scheduler& scheduler, FlockingFrame& frame,
                          core::MergeOrder order = core::build_merge_order);

}
