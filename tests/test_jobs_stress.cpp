#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "strata/core/pcg32.h"
#include "strata/jobs/parallel_for.h"
#include "strata/jobs/task_group.h"
#include "strata/jobs/thread_pool.h"

using strata::jobs::IndexRange;
using strata::jobs::PoolOptions;
using strata::jobs::TaskContext;
using strata::jobs::TaskGroup;
using strata::jobs::ThreadPool;

namespace {

struct StressTally {
    std::uint64_t failed_checks = 0;
    std::uint64_t rounds = 0;
};

std::uint64_t tree_sum(TaskContext context, std::uint64_t begin, std::uint64_t end) {
    if (end - begin <= 64) {
        std::uint64_t sum = 0;
        for (std::uint64_t value = begin; value < end; ++value) {
            sum += value;
        }
        return sum;
    }
    const std::uint64_t middle = begin + (end - begin) / 2;
    std::uint64_t left = 0;
    TaskGroup group(context);
    group.run([&left, begin, middle](TaskContext inner) { left = tree_sum(inner, begin, middle); });
    const std::uint64_t right = tree_sum(context, middle, end);
    group.wait();
    return left + right;
}

std::uint32_t reduction_bits(TaskContext context, std::size_t count, std::size_t grain) {
    const IndexRange range{0, count};
    std::vector<float> partials(strata::jobs::leaf_count(range, grain), 0.0f);
    strata::jobs::parallel_for(context, range, grain, [&](IndexRange leaf, std::uint32_t) {
        float sum = 0.0f;
        for (std::size_t index = leaf.begin; index < leaf.end; ++index) {
            sum += 1.0f / static_cast<float>(index + 3);
        }
        partials[strata::jobs::leaf_index(range, grain, leaf)] = sum;
    });
    float total = 0.0f;
    for (float partial : partials) {
        total += partial;
    }
    return std::bit_cast<std::uint32_t>(total);
}

void stress_round(ThreadPool& pool, strata::core::Pcg32& random, StressTally& tally) {
    const std::size_t count = random.bounded(20000) + 1;
    const std::size_t grain = random.bounded(300) + 1;
    const std::uint64_t tree_end = random.bounded(30000) + 1;
    const std::uint32_t tiny_tasks = random.bounded(2000);

    std::vector<std::atomic<std::uint8_t>> hits(count);
    std::atomic<std::uint64_t> tiny_count{0};
    std::atomic<std::uint64_t> nested_cells{0};
    std::uint64_t tree_result = 0;
    std::uint32_t bits_pool = 0;

    pool.enter([&](TaskContext context) {
        TaskGroup group(context);
        group.run([&](TaskContext inner) {
            strata::jobs::parallel_for(inner, IndexRange{0, count}, grain,
                                       [&](IndexRange leaf, TaskContext leaf_context) {
                                           for (std::size_t index = leaf.begin; index < leaf.end;
                                                ++index) {
                                               hits[index].fetch_add(1, std::memory_order_relaxed);
                                           }
                                           if (leaf.begin % (grain * 16) == 0) {
                                               strata::jobs::parallel_for(
                                                   leaf_context, IndexRange{0, 40}, 3,
                                                   [&](IndexRange cell, std::uint32_t) {
                                                       nested_cells.fetch_add(cell.size());
                                                   });
                                           }
                                       });
        });
        group.run([&](TaskContext inner) { tree_result = tree_sum(inner, 0, tree_end); });
        group.run([&](TaskContext inner) {
            TaskGroup tiny(inner);
            for (std::uint32_t index = 0; index < tiny_tasks; ++index) {
                tiny.run([&tiny_count] { tiny_count.fetch_add(1, std::memory_order_relaxed); });
            }
        });
        group.run([&](TaskContext inner) { bits_pool = reduction_bits(inner, count, grain); });
    });

    std::uint64_t expected_nested = 0;
    for (std::size_t leaf = 0; leaf < strata::jobs::leaf_count(IndexRange{0, count}, grain); ++leaf) {
        expected_nested += (leaf * grain) % (grain * 16) == 0 ? 40 : 0;
    }
    std::uint64_t failures = 0;
    for (const auto& hit : hits) {
        failures += hit.load() == 1 ? 0 : 1;
    }
    failures += nested_cells.load() == expected_nested ? 0 : 1;
    failures += tree_result == tree_end * (tree_end - 1) / 2 ? 0 : 1;
    failures += tiny_count.load() == tiny_tasks ? 0 : 1;

    ThreadPool inline_pool(1);
    const std::uint32_t bits_inline =
        inline_pool.enter([&](TaskContext context) { return reduction_bits(context, count, grain); });
    failures += bits_pool == bits_inline ? 0 : 1;

    tally.failed_checks += failures;
    ++tally.rounds;
}

StressTally run_stress(std::uint32_t threads) {
    StressTally tally;
    strata::core::Pcg32 random(0x5eed0000u + threads, 17);
    for (int pool_index = 0; pool_index < 3; ++pool_index) {
        PoolOptions options;
        options.thread_count = threads;
        options.deque_capacity = 4;
        if (pool_index == 1) {
            options.spin_rounds = 0;
            options.yield_rounds = 0;
        }
        if (pool_index == 2) {
            options.record_timing = false;
        }
        ThreadPool pool(options);
        for (int round = 0; round < 120; ++round) {
            stress_round(pool, random, tally);
        }
    }
    return tally;
}

void check_stress(std::uint32_t threads) {
    const StressTally tally = run_stress(threads);
    CHECK(tally.rounds == 360);
    CHECK(tally.failed_checks == 0);
}

}

TEST_CASE("job system stress with 1 thread", "[stress][t1]") {
    check_stress(1);
}

TEST_CASE("job system stress with 2 threads", "[stress][t2]") {
    check_stress(2);
}

TEST_CASE("job system stress with 8 threads", "[stress][t8]") {
    check_stress(8);
}

TEST_CASE("job system stress with 14 threads", "[stress][t14]") {
    check_stress(14);
}
