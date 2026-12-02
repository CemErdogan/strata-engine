#include <algorithm>
#include <thread>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "strata/jobs/parallel_for.h"
#include "strata/jobs/thread_pool.h"

using strata::jobs::IndexRange;
using strata::jobs::PoolOptions;
using strata::jobs::TaskContext;
using strata::jobs::ThreadPool;

namespace {

constexpr std::uint32_t thread_counts[] = {1, 2, 4, 8, 14};

struct CoverageResult {
    bool every_index_once = true;
    bool workers_in_range = true;
    std::uint64_t leaf_calls = 0;
};

CoverageResult cover(ThreadPool& pool, IndexRange range, std::size_t grain) {
    std::vector<std::atomic<std::uint32_t>> hits(range.end);
    std::atomic<std::uint64_t> leaf_calls{0};
    std::atomic<bool> workers_in_range{true};
    const std::uint32_t threads = pool.thread_count();
    pool.parallel_for(range, grain, [&](IndexRange leaf, std::uint32_t worker) {
        if (worker >= threads) {
            workers_in_range.store(false);
        }
        leaf_calls.fetch_add(1, std::memory_order_relaxed);
        for (std::size_t index = leaf.begin; index < leaf.end; ++index) {
            hits[index].fetch_add(1, std::memory_order_relaxed);
        }
    });
    CoverageResult result;
    for (std::size_t index = 0; index < range.end; ++index) {
        const std::uint32_t expected = index >= range.begin ? 1u : 0u;
        result.every_index_once = result.every_index_once && hits[index].load() == expected;
    }
    result.workers_in_range = workers_in_range.load();
    result.leaf_calls = leaf_calls.load();
    return result;
}

std::vector<IndexRange> recorded_leaves(ThreadPool& pool, IndexRange range, std::size_t grain) {
    std::vector<IndexRange> leaves(strata::jobs::leaf_count(range, grain));
    pool.parallel_for(range, grain, [&](IndexRange leaf, std::uint32_t) {
        leaves[strata::jobs::leaf_index(range, grain, leaf)] = leaf;
    });
    return leaves;
}

std::uint32_t ordered_float_reduction_bits(ThreadPool& pool) {
    constexpr std::size_t count = 100003;
    constexpr std::size_t grain = 97;
    const IndexRange range{0, count};
    std::vector<float> partials(strata::jobs::leaf_count(range, grain), 0.0f);
    pool.parallel_for(range, grain, [&](IndexRange leaf, std::uint32_t) {
        float sum = 0.0f;
        for (std::size_t index = leaf.begin; index < leaf.end; ++index) {
            sum += 1.0f / static_cast<float>(index + 1);
        }
        partials[strata::jobs::leaf_index(range, grain, leaf)] = sum;
    });
    float total = 0.0f;
    for (float partial : partials) {
        total += partial;
    }
    return std::bit_cast<std::uint32_t>(total);
}

}

TEST_CASE("leaf helpers describe grain aligned leaves") {
    const IndexRange range{3, 13};
    CHECK(strata::jobs::leaf_count(range, 4) == 3);
    CHECK(strata::jobs::leaf_range(range, 4, 0) == IndexRange{3, 7});
    CHECK(strata::jobs::leaf_range(range, 4, 2) == IndexRange{11, 13});
    CHECK(strata::jobs::leaf_index(range, 4, IndexRange{11, 13}) == 2);
    CHECK(strata::jobs::leaf_count(IndexRange{5, 5}, 4) == 0);
    CHECK(strata::jobs::leaf_count(IndexRange{0, 1}, 1000) == 1);
    const std::size_t huge = std::size_t{1} << 62;
    CHECK(strata::jobs::leaf_range(IndexRange{0, 10}, huge, 0) == IndexRange{0, 10});
}

TEST_CASE("parallel_for visits every index exactly once for every range, grain and thread count") {
    const IndexRange ranges[] = {{0, 0}, {7, 7}, {0, 1}, {5, 6}, {0, 7}, {3, 1000}, {0, 100003}};
    const std::size_t grains[] = {1, 3, 64, 4096, std::size_t{1} << 40};
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        for (const IndexRange range : ranges) {
            for (const std::size_t grain : grains) {
                const CoverageResult result = cover(pool, range, grain);
                CAPTURE(threads, range.begin, range.end, grain);
                CHECK(result.every_index_once);
                CHECK(result.workers_in_range);
                CHECK(result.leaf_calls == strata::jobs::leaf_count(range, grain));
            }
        }
    }
}

TEST_CASE("the split tree depends only on range and grain") {
    const IndexRange range{11, 50011};
    for (const std::size_t grain : {std::size_t{1}, std::size_t{7}, std::size_t{1000}}) {
        std::vector<IndexRange> expected;
        for (std::size_t index = 0; index < strata::jobs::leaf_count(range, grain); ++index) {
            expected.push_back(strata::jobs::leaf_range(range, grain, index));
        }
        for (std::uint32_t threads : thread_counts) {
            ThreadPool pool(threads);
            CAPTURE(grain, threads);
            CHECK(recorded_leaves(pool, range, grain) == expected);
        }
    }
}

TEST_CASE("per-leaf partial sums combined in leaf order are bit identical across thread counts") {
    ThreadPool reference_pool(1);
    const std::uint32_t reference = ordered_float_reduction_bits(reference_pool);
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        for (int repeat = 0; repeat < 3; ++repeat) {
            CHECK(ordered_float_reduction_bits(pool) == reference);
        }
    }
}

TEST_CASE("nested parallel_for from inside a leaf covers the whole product range") {
    constexpr std::size_t rows = 48;
    constexpr std::size_t columns = 700;
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        std::vector<std::atomic<std::uint32_t>> hits(rows * columns);
        pool.parallel_for(IndexRange{0, rows}, 1, [&](IndexRange row_range, TaskContext context) {
            for (std::size_t row = row_range.begin; row < row_range.end; ++row) {
                strata::jobs::parallel_for(
                    context, IndexRange{0, columns}, 16, [&, row](IndexRange column_range, std::uint32_t) {
                        for (std::size_t column = column_range.begin; column < column_range.end;
                             ++column) {
                            hits[row * columns + column].fetch_add(1, std::memory_order_relaxed);
                        }
                    });
            }
        });
        const bool every_cell_once =
            std::all_of(hits.begin(), hits.end(), [](const auto& hit) { return hit.load() == 1; });
        CAPTURE(threads);
        CHECK(every_cell_once);
    }
}

TEST_CASE("enter hands the caller context zero and returns the callable result") {
    for (std::uint32_t threads : thread_counts) {
        ThreadPool pool(threads);
        const std::uint32_t worker = pool.enter([](TaskContext context) {
            return context.worker_index();
        });
        CHECK(worker == 0);
        CHECK(pool.worker_thread_count() == threads - 1);
    }
}

TEST_CASE("every context takes part: one leaf per context waits until all leaves have started") {
    for (std::uint32_t threads : {2u, 4u, 8u, 14u}) {
        ThreadPool pool(threads);
        bool distinct_workers = true;
        for (int round = 0; round < 50; ++round) {
            std::atomic<std::uint32_t> started{0};
            std::vector<std::atomic<std::uint32_t>> runs_on(threads);
            pool.parallel_for(IndexRange{0, threads}, 1, [&](IndexRange, std::uint32_t worker) {
                runs_on[worker].fetch_add(1);
                started.fetch_add(1);
                while (started.load() < threads) {
                    std::this_thread::yield();
                }
            });
            for (const auto& count : runs_on) {
                distinct_workers = distinct_workers && count.load() == 1;
            }
        }
        CAPTURE(threads);
        CHECK(distinct_workers);
    }
}

TEST_CASE("a context parked on a join is woken by work pushed after it parked") {
    PoolOptions options;
    options.thread_count = 2;
    options.spin_rounds = 0;
    options.yield_rounds = 0;
    ThreadPool pool(options);
    for (int round = 0; round < 300; ++round) {
        std::atomic<std::uint32_t> nested_runs{0};
        pool.parallel_for(IndexRange{0, 2}, 1, [&](IndexRange outer, TaskContext context) {
            if (outer.begin == 0) {
                return;
            }
            std::atomic<std::uint32_t> started{0};
            strata::jobs::parallel_for(context, IndexRange{0, 2}, 1,
                                       [&](IndexRange, std::uint32_t) {
                                           nested_runs.fetch_add(1);
                                           started.fetch_add(1);
                                           while (started.load() < 2) {
                                               std::this_thread::yield();
                                           }
                                       });
        });
        REQUIRE(nested_runs.load() == 2);
    }
}
