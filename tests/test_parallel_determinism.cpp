#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cstdint>
#include <memory>
#include <vector>

#include "strata/baseline/workload_factory.h"
#include "strata/core/merge_order.h"
#include "strata/core/hash64.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/fixed_step_loop.h"
#include "scene_catalog_fixture.h"
#include "strata/sim/workload.h"

namespace {

using strata::jobs::PoolOptions;
using strata::jobs::ThreadPool;
using strata::sim::Architecture;
using strata::sim::LogicalPosition;
using strata::sim::WorkloadConfig;
using strata::sim::WorkloadId;

constexpr std::uint32_t tested_thread_counts[] = {1, 2, 4, 8, 14};

ThreadPool make_pool(std::uint32_t threads) {
    PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return ThreadPool(options);
}

std::vector<std::uint64_t> particles_hash_stream(std::uint32_t threads, std::uint64_t ticks, std::uint64_t seed) {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("particles");
    REQUIRE(scene != nullptr);
    ThreadPool pool = make_pool(threads);
    strata::sim::SceneState state;
    state.seed = seed;
    state.threads = threads;
    state.pool = &pool;
    std::vector<std::uint64_t> hashes;
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        strata::sim::run_fixed_steps(*scene, state, 1);
        hashes.push_back(strata::sim::scene_state_hash(state).value_or(0));
    }
    return hashes;
}

std::uint64_t positions_hash(const std::vector<LogicalPosition>& positions) {
    strata::core::Hash64Stream stream;
    for (const LogicalPosition& position : positions) {
        stream.update_value(position.logical_id);
        stream.update_value(std::bit_cast<std::uint32_t>(position.x));
        stream.update_value(std::bit_cast<std::uint32_t>(position.y));
    }
    return stream.digest();
}

std::vector<std::uint64_t> workload_hash_stream(WorkloadId id, std::uint32_t threads, std::uint32_t entities,
                                                std::uint32_t ticks, std::uint64_t seed) {
    ThreadPool pool = make_pool(threads);
    WorkloadConfig config;
    config.seed = seed;
    config.entity_count = entities;
    config.threads = threads;
    config.pool = &pool;
    std::unique_ptr<strata::sim::Workload> workload =
        strata::baseline::create_workload(Architecture::strata, id, config);
    REQUIRE(workload != nullptr);
    std::vector<std::uint64_t> hashes;
    std::vector<LogicalPosition> positions;
    for (std::uint32_t tick = 0; tick < ticks; ++tick) {
        workload->step();
        workload->export_positions(positions);
        hashes.push_back(positions_hash(positions) ^ (std::uint64_t{workload->entity_count()} << 1));
    }
    return hashes;
}

void check_particles_across_threads(std::uint64_t ticks) {
    const std::vector<std::uint64_t> reference = particles_hash_stream(1, ticks, 1);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        CHECK(particles_hash_stream(threads, ticks, 1) == reference);
    }
}

void check_workload_across_threads(WorkloadId id, std::uint32_t entities, std::uint32_t ticks) {
    for (const std::uint64_t seed : {std::uint64_t{1}, std::uint64_t{4}}) {
        const std::vector<std::uint64_t> reference = workload_hash_stream(id, 1, entities, ticks, seed);
        for (const std::uint32_t threads : tested_thread_counts) {
            INFO("seed " << seed << " threads " << threads);
            CHECK(workload_hash_stream(id, threads, entities, ticks, seed) == reference);
        }
    }
}

}

TEST_CASE("particles hash stream is identical for every thread count", "[quick]") {
    check_particles_across_threads(40);
}

TEST_CASE("W1 positions are bit identical for every thread count", "[quick]") {
    check_workload_across_threads(WorkloadId::w1_flocking, 6000, 12);
}

TEST_CASE("W2 positions are bit identical for every thread count", "[quick]") {
    check_workload_across_threads(WorkloadId::w2_particles, 12000, 20);
}

TEST_CASE("W4 positions and counts are bit identical for every thread count", "[quick]") {
    check_workload_across_threads(WorkloadId::w4_churn, 8000, 20);
}

TEST_CASE("W3 positions are bit identical for every thread count", "[quick]") {
    check_workload_across_threads(WorkloadId::w3_pile, 6000, 40);
}

TEST_CASE("strata W3 matches the object oriented baseline bit for bit at every thread count", "[quick]") {
    WorkloadConfig config;
    config.seed = 5;
    config.entity_count = 3000;
    auto reference = strata::baseline::create_workload(Architecture::oop, WorkloadId::w3_pile, config);
    REQUIRE(reference != nullptr);
    for (int tick = 0; tick < 60; ++tick) {
        reference->step();
    }
    std::vector<LogicalPosition> expected;
    reference->export_positions(expected);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        const std::vector<std::uint64_t> stream = workload_hash_stream(WorkloadId::w3_pile, threads, 3000, 60, 5);
        CHECK(stream.back() == (positions_hash(expected) ^ (std::uint64_t{expected.size()} << 1)));
    }
}

TEST_CASE("repeated runs at a fixed thread count give the same stream", "[quick]") {
    CHECK(particles_hash_stream(8, 30, 3) == particles_hash_stream(8, 30, 3));
    CHECK(workload_hash_stream(WorkloadId::w4_churn, 8, 6000, 15, 2) ==
          workload_hash_stream(WorkloadId::w4_churn, 8, 6000, 15, 2));
    CHECK(workload_hash_stream(WorkloadId::w1_flocking, 14, 4000, 10, 2) ==
          workload_hash_stream(WorkloadId::w1_flocking, 14, 4000, 10, 2));
}

TEST_CASE("strata W1 matches the object oriented baseline bit for bit at every thread count", "[quick]") {
    WorkloadConfig config;
    config.seed = 5;
    config.entity_count = 3000;
    auto reference = strata::baseline::create_workload(Architecture::oop, WorkloadId::w1_flocking, config);
    REQUIRE(reference != nullptr);
    for (int tick = 0; tick < 30; ++tick) {
        reference->step();
    }
    std::vector<LogicalPosition> expected;
    reference->export_positions(expected);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        const std::vector<std::uint64_t> stream = workload_hash_stream(WorkloadId::w1_flocking, threads, 3000, 30, 5);
        CHECK(stream.back() == (positions_hash(expected) ^ (std::uint64_t{expected.size()} << 1)));
    }
}

TEST_CASE("particles hash stream is identical for every thread count over 600 ticks", "[full]") {
    check_particles_across_threads(600);
}

TEST_CASE("workload positions are bit identical for every thread count over long horizons", "[full]") {
    check_workload_across_threads(WorkloadId::w1_flocking, 20000, 120);
    check_workload_across_threads(WorkloadId::w2_particles, 50000, 300);
    check_workload_across_threads(WorkloadId::w4_churn, 30000, 300);
    check_workload_across_threads(WorkloadId::w3_pile, 8000, 300);
}
