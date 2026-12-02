#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "strata/baseline/workload_factory.h"
#include "strata/core/merge_order.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/world.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/spatial_grid.h"
#include "strata/sim/workload.h"

namespace {

using strata::sim::Architecture;
using strata::sim::LogicalPosition;
using strata::sim::Workload;
using strata::sim::WorkloadConfig;
using strata::sim::WorkloadId;

constexpr std::array<Architecture, 3> architectures = {Architecture::oop, Architecture::entt, Architecture::strata};

std::unique_ptr<Workload> make(Architecture architecture, WorkloadId id, std::uint32_t entities, std::uint64_t seed) {
    WorkloadConfig config;
    config.seed = seed;
    config.entity_count = entities;
    auto workload = strata::baseline::create_workload(architecture, id, config);
    REQUIRE(workload != nullptr);
    return workload;
}

std::vector<LogicalPosition> exported(const Workload& workload) {
    std::vector<LogicalPosition> positions;
    workload.export_positions(positions);
    return positions;
}

bool bit_identical(const std::vector<LogicalPosition>& left, const std::vector<LogicalPosition>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (left[index].logical_id != right[index].logical_id ||
            std::bit_cast<std::uint32_t>(left[index].x) != std::bit_cast<std::uint32_t>(right[index].x) ||
            std::bit_cast<std::uint32_t>(left[index].y) != std::bit_cast<std::uint32_t>(right[index].y)) {
            return false;
        }
    }
    return true;
}

double relative_difference(float left, float right) {
    const double scale = std::max({1.0, std::fabs(static_cast<double>(left)), std::fabs(static_cast<double>(right))});
    return std::fabs(static_cast<double>(left) - static_cast<double>(right)) / scale;
}

double worst_relative_difference(const std::vector<LogicalPosition>& left, const std::vector<LogicalPosition>& right) {
    REQUIRE(left.size() == right.size());
    double worst = 0.0;
    for (std::size_t index = 0; index < left.size(); ++index) {
        REQUIRE(left[index].logical_id == right[index].logical_id);
        worst = std::max(worst, relative_difference(left[index].x, right[index].x));
        worst = std::max(worst, relative_difference(left[index].y, right[index].y));
    }
    return worst;
}

bool moved(const std::vector<LogicalPosition>& before, const std::vector<LogicalPosition>& after) {
    std::size_t changed = 0;
    const std::size_t shared = std::min(before.size(), after.size());
    for (std::size_t index = 0; index < shared; ++index) {
        if (before[index].x != after[index].x || before[index].y != after[index].y) {
            ++changed;
        }
    }
    return changed * 2 > shared;
}

constexpr double equivalence_tolerance = 1.0e-3;

}

TEST_CASE("W2 positions are bit identical across architectures after 600 ticks") {
    for (const std::uint64_t seed : {1ULL, 9ULL}) {
        std::vector<std::vector<LogicalPosition>> results;
        for (const Architecture architecture : architectures) {
            auto workload = make(architecture, WorkloadId::w2_particles, 2000, seed);
            const auto initial = exported(*workload);
            for (int tick = 0; tick < 600; ++tick) {
                workload->step();
            }
            REQUIRE(workload->entity_count() == 2000);
            const auto final_positions = exported(*workload);
            CHECK(moved(initial, final_positions));
            results.push_back(final_positions);
        }
        CHECK(bit_identical(results[0], results[1]));
        CHECK(bit_identical(results[0], results[2]));
    }
}

TEST_CASE("W1 positions agree within the relative tolerance after 120 ticks") {
    for (const std::uint64_t seed : {1ULL, 5ULL}) {
        std::vector<std::vector<LogicalPosition>> results;
        for (const Architecture architecture : architectures) {
            auto workload = make(architecture, WorkloadId::w1_flocking, 3000, seed);
            const auto initial = exported(*workload);
            for (int tick = 0; tick < 120; ++tick) {
                workload->step();
            }
            REQUIRE(workload->entity_count() == 3000);
            const auto final_positions = exported(*workload);
            CHECK(moved(initial, final_positions));
            results.push_back(final_positions);
        }
        CHECK(worst_relative_difference(results[0], results[1]) <= equivalence_tolerance);
        CHECK(worst_relative_difference(results[0], results[2]) <= equivalence_tolerance);
    }
}

TEST_CASE("W1 builds its neighbour grid with the same range count in every architecture") {
    for (const std::uint32_t entities : {3000U, 20000U}) {
        const std::uint32_t expected = strata::sim::grid_range_count_for(entities);
        for (const Architecture architecture : architectures) {
            auto workload = make(architecture, WorkloadId::w1_flocking, entities, 1);
            workload->step();
            INFO("architecture " << strata::sim::architecture_name(architecture) << " entities " << entities);
            CHECK(workload->neighbour_grid_range_count().value_or(0) == expected);
        }
    }
    CHECK(strata::sim::grid_range_count_for(20000) > 1);
}

TEST_CASE("W4 entity counts match exactly at every tick and positions agree after 120 ticks") {
    for (const std::uint64_t seed : {1ULL, 3ULL}) {
        std::vector<std::unique_ptr<Workload>> workloads;
        for (const Architecture architecture : architectures) {
            workloads.push_back(make(architecture, WorkloadId::w4_churn, 3000, seed));
        }
        std::vector<LogicalPosition> initial = exported(*workloads[0]);
        for (int tick = 0; tick < 120; ++tick) {
            for (auto& workload : workloads) {
                workload->step();
            }
            REQUIRE(workloads[0]->entity_count() == workloads[1]->entity_count());
            REQUIRE(workloads[0]->entity_count() == workloads[2]->entity_count());
            REQUIRE(workloads[0]->entity_count() > 0);
        }
        const auto oop = exported(*workloads[0]);
        const auto entt = exported(*workloads[1]);
        const auto strata = exported(*workloads[2]);
        CHECK(worst_relative_difference(oop, entt) <= equivalence_tolerance);
        CHECK(worst_relative_difference(oop, strata) <= equivalence_tolerance);
        CHECK(moved(initial, oop));
    }
}

TEST_CASE("W3 positions agree within the relative tolerance after 300 ticks") {
    for (const std::uint64_t seed : {1ULL, 2ULL}) {
        std::vector<std::unique_ptr<Workload>> workloads;
        for (const Architecture architecture : architectures) {
            workloads.push_back(make(architecture, WorkloadId::w3_pile, 2000, seed));
        }
        const std::vector<LogicalPosition> initial = exported(*workloads[0]);
        for (int tick = 0; tick < 300; ++tick) {
            for (auto& workload : workloads) {
                workload->step();
            }
        }
        REQUIRE(workloads[0]->entity_count() == 2003);
        REQUIRE(workloads[1]->entity_count() == 2003);
        REQUIRE(workloads[2]->entity_count() == 2003);
        const auto oop = exported(*workloads[0]);
        const auto entt = exported(*workloads[1]);
        const auto strata = exported(*workloads[2]);
        CHECK(moved(initial, oop));
        CHECK(worst_relative_difference(oop, entt) <= equivalence_tolerance);
        CHECK(bit_identical(oop, entt));
        if constexpr (strata::core::build_merge_order == strata::core::MergeOrder::canonical) {
            CHECK(worst_relative_difference(oop, strata) <= equivalence_tolerance);
            CHECK(bit_identical(oop, strata));
        } else {
            WARN("unordered build: strata solves contacts in completion order, so it is not compared with the baselines");
        }
    }
}

TEST_CASE("the shuffled object heap changes addresses and not results") {
    const std::array<std::pair<WorkloadId, std::uint32_t>, 4> cases = {{
        {WorkloadId::w1_flocking, 60},
        {WorkloadId::w2_particles, 200},
        {WorkloadId::w3_pile, 120},
        {WorkloadId::w4_churn, 200},
    }};
    for (const auto& [id, ticks] : cases) {
        WorkloadConfig config;
        config.seed = 3;
        config.entity_count = 1500;
        auto sequential = strata::baseline::create_workload(Architecture::oop, id, config);
        config.heap_order = strata::sim::HeapOrder::shuffled;
        auto shuffled = strata::baseline::create_workload(Architecture::oop, id, config);
        REQUIRE(sequential != nullptr);
        REQUIRE(shuffled != nullptr);
        for (std::uint32_t tick = 0; tick < ticks; ++tick) {
            sequential->step();
            shuffled->step();
            REQUIRE(sequential->entity_count() == shuffled->entity_count());
        }
        INFO(strata::sim::workload_name(id));
        CHECK(bit_identical(exported(*sequential), exported(*shuffled)));
    }
}

namespace {

struct ParticleOutcome {
    std::vector<LogicalPosition> positions;
    std::uint64_t world_hash = 0;
};

ParticleOutcome run_particles(Architecture architecture, strata::sim::Iteration iteration, std::uint32_t threads,
                              std::uint32_t changed_chunk_percent, std::uint32_t ticks) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    strata::jobs::ThreadPool pool(options);
    WorkloadConfig config;
    config.seed = 4;
    config.entity_count = 6000;
    config.threads = threads;
    config.pool = &pool;
    config.changed_chunk_percent = changed_chunk_percent;
    config.iteration = iteration;
    auto workload = strata::baseline::create_workload(architecture, WorkloadId::w2_particles, config);
    REQUIRE(workload != nullptr);
    for (std::uint32_t tick = 0; tick < ticks; ++tick) {
        workload->step();
    }
    REQUIRE(workload->entity_count() == config.entity_count);
    ParticleOutcome outcome;
    outcome.positions = exported(*workload);
    const strata::sim::SnapshotTarget target = workload->snapshot_target();
    if (target.world != nullptr) {
        outcome.world_hash = target.world->state_hash();
    }
    return outcome;
}

}

TEST_CASE("the fused strata W2 system matches the four split systems bit for bit after 600 ticks") {
    using strata::sim::Iteration;
    for (const std::uint32_t changed_chunk_percent : {100U, 40U}) {
        const ParticleOutcome split = run_particles(Architecture::strata, Iteration::standard, 1, changed_chunk_percent, 600);
        REQUIRE(split.world_hash != 0);
        for (const std::uint32_t threads : {1U, 4U, 8U}) {
            const ParticleOutcome fused = run_particles(Architecture::strata, Iteration::fused, threads,
                                                        changed_chunk_percent, 600);
            INFO("changed chunks " << changed_chunk_percent << " threads " << threads);
            CHECK(bit_identical(split.positions, fused.positions));
            CHECK(split.world_hash == fused.world_hash);
        }
    }
}

TEST_CASE("the owning EnTT W2 group matches the views and the strata result bit for bit after 600 ticks") {
    using strata::sim::Iteration;
    const ParticleOutcome views = run_particles(Architecture::entt, Iteration::standard, 1, 100, 600);
    const ParticleOutcome group = run_particles(Architecture::entt, Iteration::group, 1, 100, 600);
    const ParticleOutcome strata_split = run_particles(Architecture::strata, Iteration::standard, 1, 100, 600);
    CHECK(bit_identical(views.positions, group.positions));
    CHECK(bit_identical(strata_split.positions, group.positions));
}

TEST_CASE("the iteration variants exist for W2 only and refuse other workloads and architectures") {
    using strata::sim::Iteration;
    WorkloadConfig config;
    config.entity_count = 100;
    for (const WorkloadId id : {WorkloadId::w1_flocking, WorkloadId::w3_pile, WorkloadId::w4_churn}) {
        config.iteration = Iteration::group;
        CHECK(strata::baseline::create_workload(Architecture::entt, id, config) == nullptr);
        config.iteration = Iteration::fused;
        CHECK(strata::baseline::create_workload(Architecture::strata, id, config) == nullptr);
    }
    config.iteration = Iteration::fused;
    CHECK(strata::baseline::create_workload(Architecture::entt, WorkloadId::w2_particles, config) == nullptr);
    config.iteration = Iteration::group;
    CHECK(strata::baseline::create_workload(Architecture::strata, WorkloadId::w2_particles, config) == nullptr);
    CHECK(strata::baseline::create_workload(Architecture::oop, WorkloadId::w2_particles, config) == nullptr);
    config.iteration = Iteration::fused;
    const auto fused = strata::baseline::create_workload(Architecture::strata, WorkloadId::w2_particles, config);
    REQUIRE(fused != nullptr);
    const strata::ecs::Scheduler* scheduler = fused->schedule_source();
    REQUIRE(scheduler != nullptr);
    REQUIRE(scheduler->system_count() == 1);
    CHECK(scheduler->system(0).name == "particles");
}

TEST_CASE("W4 produces structural churn in the strata architecture") {
    auto workload = make(Architecture::strata, WorkloadId::w4_churn, 3000, 1);
    for (int tick = 0; tick < 60; ++tick) {
        workload->step();
    }
    const auto stats = workload->storage_stats();
    CHECK(stats.container_count >= 3);
    CHECK(stats.entities == workload->entity_count());
}

TEST_CASE("every architecture reports storage statistics for every workload") {
    for (const WorkloadId id :
         {WorkloadId::w1_flocking, WorkloadId::w2_particles, WorkloadId::w3_pile, WorkloadId::w4_churn}) {
        for (const Architecture architecture : architectures) {
            auto workload = make(architecture, id, 500, 2);
            workload->step();
            const auto stats = workload->storage_stats();
            const std::size_t container_bodies = id == WorkloadId::w3_pile ? 3 : 0;
            CHECK(stats.entities == 500 + container_bodies);
            CHECK(stats.payload_bytes > 0);
            CHECK(stats.reserved_bytes >= stats.payload_bytes);
            CHECK(stats.bytes_per_entity() > 0.0);
            CHECK(stats.fill_ratio > 0.0);
            CHECK(stats.fill_ratio <= 1.0);
            CHECK(workload->tick() == 1);
        }
    }
}

namespace {

std::vector<std::pair<std::string, std::uint32_t>> strata_stage_layout(WorkloadId id) {
    auto workload = make(Architecture::strata, id, 200, 1);
    const strata::ecs::Scheduler* scheduler = workload->schedule_source();
    REQUIRE(scheduler != nullptr);
    std::vector<std::pair<std::string, std::uint32_t>> layout;
    for (std::size_t index = 0; index < scheduler->system_count(); ++index) {
        layout.emplace_back(scheduler->system(index).name, scheduler->layout().stage_of_system[index]);
    }
    return layout;
}

}

TEST_CASE("the strata workloads have the documented stage layouts") {
    using Layout = std::vector<std::pair<std::string, std::uint32_t>>;
    CHECK(strata_stage_layout(WorkloadId::w2_particles) ==
          Layout{{"accelerate", 0}, {"integrate", 1}, {"spin", 0}, {"heat", 2}});
    CHECK(strata_stage_layout(WorkloadId::w1_flocking) == Layout{{"grid_build", 0}, {"steer", 1}, {"integrate", 2}});
    CHECK(strata_stage_layout(WorkloadId::w4_churn) ==
          Layout{{"age", 0}, {"ignite", 0}, {"burn", 0}, {"mark", 0}, {"unmark", 0}, {"move", 1}, {"drift", 2}, {"spawn", 0}});
    CHECK(strata_stage_layout(WorkloadId::w3_pile) ==
          Layout{{"body_gather", 0}, {"contacts", 1}, {"solve", 2}, {"body_integrate", 3}});
    CHECK(make(Architecture::oop, WorkloadId::w2_particles, 10, 1)->schedule_source() == nullptr);
    CHECK(make(Architecture::entt, WorkloadId::w2_particles, 10, 1)->schedule_source() == nullptr);
}
