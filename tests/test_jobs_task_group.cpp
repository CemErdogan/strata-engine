#include <atomic>
#include <cstdint>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "strata/jobs/parallel_for.h"
#include "strata/jobs/task_group.h"
#include "strata/jobs/thread_pool.h"

using strata::jobs::IndexRange;
using strata::jobs::PoolOptions;
using strata::jobs::TaskContext;
using strata::jobs::TaskGroup;
using strata::jobs::ThreadPool;

namespace {

constexpr std::uint32_t thread_counts[] = {1, 2, 4, 8, 14};

std::uint64_t sequential_fibonacci(std::uint32_t n) {
    return n < 2 ? n : sequential_fibonacci(n - 1) + sequential_fibonacci(n - 2);
}

std::uint64_t task_fibonacci(TaskContext context, std::uint32_t n) {
    if (n < 2) {
        return n;
    }
    std::uint64_t left = 0;
    std::uint64_t right = 0;
    TaskGroup group(context);
    group.run([&left, n](TaskContext inner) { left = task_fibonacci(inner, n - 1); });
    right = task_fibonacci(context, n - 2);
    group.wait();
    return left + right;
}

void nested_fan_out(TaskContext context, int depth, std::atomic<std::uint64_t>& leaves) {
    if (depth == 0) {
        leaves.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    TaskGroup group(context);
    for (int child = 0; child < 6; ++child) {
        group.run([depth, &leaves](TaskContext inner) { nested_fan_out(inner, depth - 1, leaves); });
    }
}

PoolOptions parking_heavy(std::uint32_t threads) {
    PoolOptions options;
    options.thread_count = threads;
    options.spin_rounds = 0;
    options.yield_rounds = 0;
    options.deque_capacity = 2;
    return options;
}

}

TEST_CASE("many tiny tasks all run before wait returns") {
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        std::atomic<std::uint64_t> count{0};
        pool.enter([&](TaskContext context) {
            TaskGroup group(context);
            for (int index = 0; index < 20000; ++index) {
                group.run([&count] { count.fetch_add(1, std::memory_order_relaxed); });
            }
            group.wait();
        });
        CAPTURE(threads);
        CHECK(count.load() == 20000);
    }
}

TEST_CASE("tasks that spawn tasks compute the same result as the sequential recursion") {
    const std::uint64_t expected = sequential_fibonacci(20);
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        const std::uint64_t result =
            pool.enter([](TaskContext context) { return task_fibonacci(context, 20); });
        CAPTURE(threads);
        CHECK(result == expected);
    }
}

TEST_CASE("nested groups are joined by their destructors") {
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        std::atomic<std::uint64_t> leaves{0};
        pool.enter([&](TaskContext context) { nested_fan_out(context, 4, leaves); });
        CAPTURE(threads);
        CHECK(leaves.load() == 6 * 6 * 6 * 6);
    }
}

TEST_CASE("a group can be reused after wait and mixes with parallel_for in both directions") {
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        std::atomic<std::uint64_t> total{0};
        pool.enter([&](TaskContext context) {
            TaskGroup group(context);
            for (int round = 0; round < 3; ++round) {
                for (int index = 0; index < 100; ++index) {
                    group.run([&total](TaskContext inner) {
                        strata::jobs::parallel_for(inner, IndexRange{0, 64}, 8,
                                                   [&total](IndexRange leaf, std::uint32_t) {
                                                       total.fetch_add(leaf.size());
                                                   });
                    });
                }
                group.wait();
            }
            strata::jobs::parallel_for(context, IndexRange{0, 32}, 1,
                                       [&total](IndexRange, TaskContext inner) {
                                           TaskGroup leaf_group(inner);
                                           leaf_group.run([&total] { total.fetch_add(1); });
                                           leaf_group.run([&total] { total.fetch_add(1); });
                                       });
        });
        CAPTURE(threads);
        CHECK(total.load() == 3 * 100 * 64 + 32 * 2);
    }
}

TEST_CASE("parking without spinning still completes every join") {
    for (std::uint32_t threads : {2u, 8u, 14u}) {
        ThreadPool pool(parking_heavy(threads));
        for (int round = 0; round < 20; ++round) {
            std::atomic<std::uint64_t> leaves{0};
            pool.enter([&](TaskContext context) { nested_fan_out(context, 3, leaves); });
            REQUIRE(leaves.load() == 216);
            std::atomic<std::uint64_t> sum{0};
            pool.parallel_for(IndexRange{0, 5000}, 13, [&sum](IndexRange leaf, std::uint32_t) {
                sum.fetch_add(leaf.size(), std::memory_order_relaxed);
            });
            REQUIRE(sum.load() == 5000);
        }
    }
}

TEST_CASE("pools can be created, used, moved and destroyed repeatedly") {
    std::uint64_t completed = 0;
    for (int iteration = 0; iteration < 60; ++iteration) {
        const std::uint32_t threads = thread_counts[iteration % 5];
        ThreadPool pool(threads);
        if (iteration % 3 == 0) {
            continue;
        }
        ThreadPool moved(std::move(pool));
        std::atomic<std::uint64_t> sum{0};
        moved.parallel_for(IndexRange{0, 1000}, 10, [&sum](IndexRange leaf, std::uint32_t) {
            sum.fetch_add(leaf.size(), std::memory_order_relaxed);
        });
        completed += sum.load() == 1000 ? 1 : 0;
    }
    CHECK(completed == 40);
}
