#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/workload.h"

namespace strata::sim {

struct BenchSettings {
    WorkloadId workload = WorkloadId::w2_particles;
    Architecture architecture = Architecture::strata;
    std::uint32_t entities = 0;
    std::uint32_t threads = 1;
    std::uint32_t warmup_ticks = 0;
    std::uint32_t measured_ticks = 0;
    std::uint32_t runs = 1;
    std::uint64_t seed = 1;
    HeapOrder heap_order = HeapOrder::sequential;
    Iteration iteration = Iteration::standard;
    bool record_timing = false;
};

struct BenchSample {
    std::uint32_t run = 0;
    std::uint32_t tick = 0;
    std::size_t entities = 0;
    double tick_ms = 0.0;
};

struct BenchResult {
    BenchSettings settings;
    std::vector<BenchSample> samples;
    StorageStats storage;
};

struct BenchSummary {
    std::size_t sample_count = 0;
    double median_ms = 0.0;
    double p95_ms = 0.0;
    double p99_ms = 0.0;
    double max_ms = 0.0;
    double ns_per_entity = 0.0;
};

std::expected<BenchResult, std::string> run_bench(const BenchSettings& settings, WorkloadFactory factory,
                                                  jobs::ThreadPool& pool, const std::atomic<bool>* cancel = nullptr);
jobs::PoolOptions bench_pool_options(std::uint32_t threads);
std::string bench_label(const BenchSettings& settings);
BenchSummary summarize_bench(const BenchResult& result);
std::string format_bench_summary(const BenchResult& result, const BenchSummary& summary);
std::string format_bench_csv(const BenchResult& result, const std::string& info_json);
std::expected<void, std::string> write_bench_csv(const std::string& path, const BenchResult& result,
                                                 const std::string& info_json);

}
