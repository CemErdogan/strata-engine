#include <benchmark/benchmark.h>

#include "strata/core/module_name.h"

static void module_name_lookup(benchmark::State& state) {
    for (auto _ : state) {
        benchmark::DoNotOptimize(strata::core::module_name());
    }
}

BENCHMARK(module_name_lookup);
