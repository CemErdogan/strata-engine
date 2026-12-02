#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include "strata/ecs/snapshot_ring.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/workload.h"

namespace strata::sim {

inline constexpr std::uint32_t default_snapshot_ring_capacity = 13;
inline constexpr std::uint32_t max_rollback_window = 64;
inline constexpr double frame_budget_ms = 1000.0 / 60.0;

struct SnapshotBenchSettings {
    WorkloadId workload = WorkloadId::w2_particles;
    std::uint32_t entities = 0;
    std::uint32_t threads = 1;
    std::uint32_t warmup_ticks = 0;
    std::uint32_t measured_ticks = 0;
    std::uint32_t runs = 1;
    std::uint64_t seed = 1;
    ecs::SnapshotMode mode = ecs::SnapshotMode::dirty;
    std::uint32_t changed_percent = 100;
    std::uint32_t ring_capacity = default_snapshot_ring_capacity;
    std::uint32_t rollback_window = 0;
};

struct SnapshotBenchSample {
    std::uint32_t run = 0;
    std::uint32_t tick = 0;
    std::size_t entities = 0;
    double step_ms = 0.0;
    double snapshot_ms = 0.0;
    std::size_t copied_bytes = 0;
    std::size_t copied_table_bytes = 0;
    std::size_t referenced_bytes = 0;
    std::size_t slot_bytes = 0;
    std::uint32_t copied_columns = 0;
    std::uint32_t referenced_columns = 0;
    std::uint32_t chunks = 0;
    std::uint32_t dirty_chunks = 0;
    double restore_ms = 0.0;
    double resimulate_ms = 0.0;

    double rollback_ms() const noexcept { return restore_ms + resimulate_ms; }
    double frame_ms() const noexcept { return step_ms + snapshot_ms + rollback_ms(); }
    double dirty_chunk_ratio() const noexcept {
        return chunks == 0 ? 0.0 : static_cast<double>(dirty_chunks) / static_cast<double>(chunks);
    }
};

struct SnapshotBenchResult {
    SnapshotBenchSettings settings;
    std::vector<SnapshotBenchSample> samples;
    ecs::SnapshotPoolStats pool;
    std::size_t carves_after_warmup = 0;
    std::size_t storage_growths_after_warmup = 0;
};

struct SnapshotBenchSummary {
    std::size_t sample_count = 0;
    double step_median_ms = 0.0;
    double snapshot_median_ms = 0.0;
    double snapshot_p95_ms = 0.0;
    double snapshot_max_ms = 0.0;
    double copied_bytes_median = 0.0;
    double slot_bytes_median = 0.0;
    double dirty_chunk_ratio_median = 0.0;
    double rollback_median_ms = 0.0;
    double rollback_p95_ms = 0.0;
    double rollback_max_ms = 0.0;
    double frame_median_ms = 0.0;
    double frame_p95_ms = 0.0;
};

std::expected<SnapshotBenchResult, std::string> run_snapshot_bench(const SnapshotBenchSettings& settings,
                                                                   jobs::ThreadPool& pool);
SnapshotBenchSummary summarize_snapshot_bench(const SnapshotBenchResult& result);
std::string format_snapshot_bench_summary(const SnapshotBenchResult& result, const SnapshotBenchSummary& summary);
std::string format_snapshot_bench_csv(const SnapshotBenchResult& result, const std::string& info_json);
std::expected<void, std::string> write_snapshot_bench_csv(const std::string& path, const SnapshotBenchResult& result,
                                                          const std::string& info_json);

}
