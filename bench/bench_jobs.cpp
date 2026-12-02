#include <cstddef>
#include <cstdint>
#include <vector>

#include <benchmark/benchmark.h>

#include "strata/jobs/thread_pool.h"

namespace {

constexpr std::size_t element_count = std::size_t{1} << 20;

void parallel_for_overhead(benchmark::State& state) {
    const auto threads = static_cast<std::uint32_t>(state.range(0));
    const auto grain = static_cast<std::size_t>(state.range(1));
    strata::jobs::ThreadPool pool(threads);
    std::vector<float> values(element_count, 1.0f);
    const strata::jobs::IndexRange range{0, element_count};
    std::vector<float> partials(strata::jobs::leaf_count(range, grain), 0.0f);
    for (auto _ : state) {
        pool.parallel_for(range, grain, [&](strata::jobs::IndexRange leaf, std::uint32_t) {
            float sum = 0.0f;
            for (std::size_t index = leaf.begin; index < leaf.end; ++index) {
                sum += values[index];
            }
            partials[strata::jobs::leaf_index(range, grain, leaf)] = sum;
        });
        benchmark::DoNotOptimize(partials.data());
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations()) *
                            static_cast<std::int64_t>(element_count));
    state.counters["leaves"] = static_cast<double>(partials.size());
}

void empty_parallel_for(benchmark::State& state) {
    const auto threads = static_cast<std::uint32_t>(state.range(0));
    const auto grain = static_cast<std::size_t>(state.range(1));
    strata::jobs::ThreadPool pool(threads);
    for (auto _ : state) {
        pool.parallel_for(strata::jobs::IndexRange{0, 4096}, grain,
                          [](strata::jobs::IndexRange leaf, std::uint32_t) {
                              benchmark::DoNotOptimize(leaf.begin);
                          });
    }
}

}

BENCHMARK(parallel_for_overhead)
    ->ArgsProduct({{1, 2, 4, 10, 14}, {1024, 65536}})
    ->ArgNames({"threads", "grain"})
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);

BENCHMARK(empty_parallel_for)
    ->ArgsProduct({{1, 2, 4, 10, 14}, {16, 1024}})
    ->ArgNames({"threads", "grain"})
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
