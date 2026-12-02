#include "strata/sim/bench_runner.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string_view>

#include "strata/core/merge_order.h"
#include "strata/core/sample_window.h"
#include "strata/core/stopwatch.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/world.h"
#include "strata/sim/snapshot_bench.h"
#include "strata/sim/strata_workloads.h"
#include "strata/sim/result_file.h"
#include "strata/sim/workload_components.h"

namespace strata::sim {
namespace {

std::string format(const char* pattern, auto... values) {
    const int length = std::snprintf(nullptr, 0, pattern, values...);
    std::string text(static_cast<std::size_t>(length) + 1, '\0');
    std::snprintf(text.data(), text.size(), pattern, values...);
    text.resize(static_cast<std::size_t>(length));
    return text;
}

double median_of_sorted(const std::vector<double>& sorted) {
    if (sorted.empty()) {
        return 0.0;
    }
    const std::size_t middle = sorted.size() / 2;
    if (sorted.size() % 2 == 1) {
        return sorted[middle];
    }
    return (sorted[middle - 1] + sorted[middle]) / 2.0;
}

std::string settings_json(const BenchSettings& settings) {
    return format(
        "{\"workload\":\"%s\",\"arch\":\"%s\",\"entities\":%u,\"threads\":%u,\"warmup\":%u,\"ticks\":%u,"
        "\"runs\":%u,\"seed\":%llu,\"merge\":\"%s\",\"contact_order\":\"%s\",\"heap\":\"%s\",\"iteration\":\"%s\","
        "\"label\":\"%s\"}",
        std::string(workload_name(settings.workload)).c_str(), std::string(architecture_name(settings.architecture)).c_str(),
        settings.entities, settings.threads, settings.warmup_ticks, settings.measured_ticks, settings.runs,
        static_cast<unsigned long long>(settings.seed), core::merge_order_name(core::build_merge_order),
        core::contact_order_name(core::build_contact_order), std::string(heap_order_name(settings.heap_order)).c_str(),
        std::string(iteration_name(settings.architecture, settings.iteration)).c_str(), bench_label(settings).c_str());
}

std::string storage_json(const StorageStats& storage) {
    return format(
        "{\"entities\":%zu,\"payload_bytes\":%zu,\"reserved_bytes\":%zu,\"containers\":%zu,\"fill_ratio\":%.6f,"
        "\"bytes_per_entity\":%.3f}",
        storage.entities, storage.payload_bytes, storage.reserved_bytes, storage.container_count, storage.fill_ratio,
        storage.bytes_per_entity());
}

bool cancel_requested(const std::atomic<bool>* cancel) {
    return cancel != nullptr && cancel->load(std::memory_order_relaxed);
}

class TimingSwitch {
public:
    TimingSwitch(jobs::ThreadPool& pool, bool enabled) noexcept : pool_(&pool), previous_(pool.timing_enabled()) {
        pool_->set_timing_enabled(enabled);
    }
    ~TimingSwitch() { pool_->set_timing_enabled(previous_); }
    TimingSwitch(const TimingSwitch&) = delete;
    TimingSwitch& operator=(const TimingSwitch&) = delete;

private:
    jobs::ThreadPool* pool_;
    bool previous_;
};

}

std::string bench_label(const BenchSettings& settings) {
    switch (settings.architecture) {
    case Architecture::oop:
        return settings.heap_order == HeapOrder::shuffled ? "OOP-shuffled" : "OOP";
    case Architecture::entt:
        return settings.iteration == Iteration::group ? "EnTT-group" : "EnTT";
    case Architecture::strata:
        break;
    }
    std::string label = "Strata-" + std::to_string(settings.threads);
    if (settings.iteration == Iteration::fused) {
        label += "-fused";
    }
    if (core::build_merge_order == core::MergeOrder::completion) {
        label += "-unordered";
    } else if (core::build_contact_order == core::ContactOrder::pair) {
        label += "-pairorder";
    }
    return label;
}

jobs::PoolOptions bench_pool_options(std::uint32_t threads) {
    jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return options;
}

std::expected<BenchResult, std::string> run_bench(const BenchSettings& settings, WorkloadFactory factory,
                                                  jobs::ThreadPool& pool, const std::atomic<bool>* cancel) {
    if (factory == nullptr) {
        return std::unexpected("no workload factory");
    }
    if (pool.thread_count() != settings.threads) {
        return std::unexpected("the thread pool size does not match the requested thread count");
    }
    if (!iteration_supported(settings.architecture, settings.workload, settings.iteration)) {
        return std::unexpected("the iteration variant is not available for this workload and architecture");
    }
    const TimingSwitch timing(pool, settings.record_timing);
    BenchResult result;
    result.settings = settings;
    result.samples.reserve(static_cast<std::size_t>(settings.runs) * settings.measured_ticks);
    WorkloadConfig config;
    config.seed = settings.seed;
    config.entity_count = settings.entities;
    config.threads = settings.threads;
    config.pool = &pool;
    config.heap_order = settings.heap_order;
    config.iteration = settings.iteration;
    for (std::uint32_t run = 0; run < settings.runs; ++run) {
        std::unique_ptr<Workload> workload = factory(settings.architecture, settings.workload, config);
        if (!workload) {
            return std::unexpected("workload is not available for this architecture");
        }
        for (std::uint32_t tick = 0; tick < settings.warmup_ticks; ++tick) {
            if (cancel_requested(cancel)) {
                return std::unexpected("cancelled");
            }
            workload->step();
        }
        core::Stopwatch stopwatch;
        for (std::uint32_t tick = 0; tick < settings.measured_ticks; ++tick) {
            if (cancel_requested(cancel)) {
                return std::unexpected("cancelled");
            }
            stopwatch.restart();
            workload->step();
            const double elapsed = stopwatch.elapsed_ms();
            result.samples.push_back(BenchSample{run, tick, workload->entity_count(), elapsed});
        }
        if (run + 1 == settings.runs) {
            result.storage = workload->storage_stats();
        }
    }
    return result;
}

BenchSummary summarize_bench(const BenchResult& result) {
    BenchSummary summary;
    std::vector<double> sorted;
    sorted.reserve(result.samples.size());
    for (const BenchSample& sample : result.samples) {
        sorted.push_back(sample.tick_ms);
    }
    std::sort(sorted.begin(), sorted.end());
    summary.sample_count = sorted.size();
    summary.median_ms = median_of_sorted(sorted);
    summary.p95_ms = core::nearest_rank_percentile(sorted, 0.95);
    summary.p99_ms = core::nearest_rank_percentile(sorted, 0.99);
    summary.max_ms = sorted.empty() ? 0.0 : sorted.back();
    if (result.settings.entities > 0) {
        summary.ns_per_entity = summary.median_ms * 1.0e6 / static_cast<double>(result.settings.entities);
    }
    return summary;
}

std::string format_bench_summary(const BenchResult& result, const BenchSummary& summary) {
    const BenchSettings& settings = result.settings;
    return format(
        "workload=%s arch=%s entities=%u threads=%u runs=%u ticks=%u median_ms=%.4f p95_ms=%.4f p99_ms=%.4f "
        "max_ms=%.4f ns_per_entity=%.2f merge=%s label=%s contact_order=%s",
        std::string(workload_name(settings.workload)).c_str(), std::string(architecture_name(settings.architecture)).c_str(),
        settings.entities, settings.threads, settings.runs, settings.measured_ticks, summary.median_ms, summary.p95_ms,
        summary.p99_ms, summary.max_ms, summary.ns_per_entity, core::merge_order_name(core::build_merge_order),
        bench_label(settings).c_str(), core::contact_order_name(core::build_contact_order));
}

std::string format_bench_csv(const BenchResult& result, const std::string& info_json) {
    std::string out;
    out += "# strata-bench-csv format=1\n";
    out += "# bench-json: " + settings_json(result.settings) + "\n";
    out += "# storage-json: " + storage_json(result.storage) + "\n";
    out += "# info-json-begin\n";
    append_commented_lines(out, info_json);
    out += "# info-json-end\n";
    out += "run,tick,entities,tick_ms\n";
    for (const BenchSample& sample : result.samples) {
        out += format("%u,%u,%zu,%.6f\n", sample.run, sample.tick, sample.entities, sample.tick_ms);
    }
    return out;
}

std::expected<void, std::string> write_bench_csv(const std::string& path, const BenchResult& result,
                                                 const std::string& info_json) {
    return write_text_file(path, format_bench_csv(result, info_json));
}

namespace {

std::string strata_label(std::uint32_t threads) {
    BenchSettings settings;
    settings.architecture = Architecture::strata;
    settings.threads = threads;
    return bench_label(settings);
}

std::string snapshot_settings_json(const SnapshotBenchSettings& settings) {
    return format(
        "{\"workload\":\"%s\",\"arch\":\"strata\",\"entities\":%u,\"threads\":%u,\"warmup\":%u,\"ticks\":%u,"
        "\"runs\":%u,\"seed\":%llu,\"mode\":\"%s\",\"changed_percent\":%u,\"ring\":%u,\"window\":%u,"
        "\"merge\":\"%s\",\"contact_order\":\"%s\",\"label\":\"%s\"}",
        std::string(workload_name(settings.workload)).c_str(), settings.entities, settings.threads,
        settings.warmup_ticks, settings.measured_ticks, settings.runs, static_cast<unsigned long long>(settings.seed),
        std::string(ecs::snapshot_mode_name(settings.mode)).c_str(), settings.changed_percent, settings.ring_capacity,
        settings.rollback_window, core::merge_order_name(core::build_merge_order),
        core::contact_order_name(core::build_contact_order), strata_label(settings.threads).c_str());
}

std::string snapshot_pool_json(const SnapshotBenchResult& result) {
    return format(
        "{\"reserved_bytes\":%zu,\"live_blocks\":%zu,\"free_blocks\":%zu,\"live_block_bytes\":%zu,"
        "\"live_payload_bytes\":%zu,\"carves\":%zu,\"carves_after_warmup\":%zu,"
        "\"slot_storage_growths_after_warmup\":%zu}",
        result.pool.reserved_bytes, result.pool.live_blocks, result.pool.free_blocks, result.pool.live_block_bytes,
        result.pool.live_payload_bytes, result.pool.carve_count, result.carves_after_warmup,
        result.storage_growths_after_warmup);
}

std::expected<void, std::string> check_snapshot_settings(const SnapshotBenchSettings& settings,
                                                         const jobs::ThreadPool& pool) {
    if (pool.thread_count() != settings.threads) {
        return std::unexpected("the thread pool size does not match the requested thread count");
    }
    if (settings.changed_percent < 1 || settings.changed_percent > workloads::all_chunks_changed_percent) {
        return std::unexpected("the changed-chunk percentage must be between 1 and 100");
    }
    if (settings.rollback_window > max_rollback_window) {
        return std::unexpected("the rollback window is larger than " + std::to_string(max_rollback_window));
    }
    if (settings.ring_capacity <= settings.rollback_window) {
        return std::unexpected("the snapshot ring must hold more slots than the rollback window");
    }
    if (settings.warmup_ticks < settings.rollback_window) {
        return std::unexpected("the warm-up must be at least as long as the rollback window");
    }
    return {};
}

void record_snapshot_stats(SnapshotBenchSample& sample, const ecs::SnapshotSlotStats& stats) {
    sample.copied_bytes = stats.copied_bytes();
    sample.copied_table_bytes = stats.copied_table_bytes;
    sample.referenced_bytes = stats.referenced_bytes();
    sample.slot_bytes = stats.slot_bytes();
    sample.copied_columns = stats.copied_columns;
    sample.referenced_columns = stats.referenced_columns;
    sample.chunks = stats.chunks;
    sample.dirty_chunks = stats.dirty_chunks;
}

std::expected<void, std::string> roll_back_and_resimulate(Workload& workload, ecs::SnapshotRing& ring,
                                                          const SnapshotTarget& target, std::uint32_t window,
                                                          SnapshotBenchSample& sample) {
    const std::uint64_t expected_hash = target.world->state_hash();
    const std::uint64_t restore_tick = target.world->tick() - window;
    core::Stopwatch stopwatch;
    const auto restored = ring.restore(*target.world, target.scheduler, restore_tick);
    sample.restore_ms = stopwatch.elapsed_ms();
    if (!restored) {
        return std::unexpected("the snapshot ring does not hold tick " + std::to_string(restore_tick));
    }
    stopwatch.restart();
    for (std::uint32_t tick = 0; tick < window; ++tick) {
        workload.step();
        static_cast<void>(ring.take(*target.world, target.scheduler));
    }
    sample.resimulate_ms = stopwatch.elapsed_ms();
    if (target.world->state_hash() != expected_hash) {
        return std::unexpected("resimulation after a restore did not reproduce the state hash");
    }
    return {};
}

double median_of(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return median_of_sorted(values);
}

double percentile_of(std::vector<double> values, double fraction) {
    std::sort(values.begin(), values.end());
    return core::nearest_rank_percentile(values, fraction);
}

double maximum_of(const std::vector<double>& values) {
    return values.empty() ? 0.0 : *std::max_element(values.begin(), values.end());
}

}

std::expected<SnapshotBenchResult, std::string> run_snapshot_bench(const SnapshotBenchSettings& settings,
                                                                   jobs::ThreadPool& pool) {
    if (auto checked = check_snapshot_settings(settings, pool); !checked) {
        return std::unexpected(checked.error());
    }
    const TimingSwitch timing(pool, false);
    SnapshotBenchResult result;
    result.settings = settings;
    result.samples.reserve(static_cast<std::size_t>(settings.runs) * settings.measured_ticks);
    WorkloadConfig config;
    config.seed = settings.seed;
    config.entity_count = settings.entities;
    config.threads = settings.threads;
    config.pool = &pool;
    config.changed_chunk_percent = settings.changed_percent;
    for (std::uint32_t run = 0; run < settings.runs; ++run) {
        std::unique_ptr<Workload> workload = make_strata_workload(settings.workload, config);
        const SnapshotTarget target = workload ? workload->snapshot_target() : SnapshotTarget{};
        if (target.world == nullptr || target.scheduler == nullptr) {
            return std::unexpected("workload has no snapshot target");
        }
        ecs::SnapshotRing ring(settings.ring_capacity, settings.mode);
        static_cast<void>(ring.take(*target.world, target.scheduler));
        for (std::uint32_t tick = 0; tick < settings.warmup_ticks; ++tick) {
            workload->step();
            static_cast<void>(ring.take(*target.world, target.scheduler));
        }
        const std::size_t carves_before = ring.pool_stats().carve_count;
        const std::size_t growths_before = ring.storage_growths();
        core::Stopwatch stopwatch;
        for (std::uint32_t tick = 0; tick < settings.measured_ticks; ++tick) {
            SnapshotBenchSample sample;
            sample.run = run;
            sample.tick = tick;
            stopwatch.restart();
            workload->step();
            sample.step_ms = stopwatch.elapsed_ms();
            stopwatch.restart();
            const ecs::SnapshotSlotStats& stats = ring.take(*target.world, target.scheduler);
            sample.snapshot_ms = stopwatch.elapsed_ms();
            record_snapshot_stats(sample, stats);
            if (settings.rollback_window > 0) {
                if (auto rolled = roll_back_and_resimulate(*workload, ring, target, settings.rollback_window, sample);
                    !rolled) {
                    return std::unexpected(rolled.error());
                }
            }
            sample.entities = workload->entity_count();
            result.samples.push_back(sample);
        }
        result.carves_after_warmup += ring.pool_stats().carve_count - carves_before;
        result.storage_growths_after_warmup += ring.storage_growths() - growths_before;
        if (run + 1 == settings.runs) {
            result.pool = ring.pool_stats();
        }
    }
    return result;
}

SnapshotBenchSummary summarize_snapshot_bench(const SnapshotBenchResult& result) {
    SnapshotBenchSummary summary;
    summary.sample_count = result.samples.size();
    std::vector<double> step, snapshot, copied, slot, ratio, rollback, frame;
    for (const SnapshotBenchSample& sample : result.samples) {
        step.push_back(sample.step_ms);
        snapshot.push_back(sample.snapshot_ms);
        copied.push_back(static_cast<double>(sample.copied_bytes));
        slot.push_back(static_cast<double>(sample.slot_bytes));
        ratio.push_back(sample.dirty_chunk_ratio());
        rollback.push_back(sample.rollback_ms());
        frame.push_back(sample.frame_ms());
    }
    summary.step_median_ms = median_of(step);
    summary.snapshot_median_ms = median_of(snapshot);
    summary.snapshot_p95_ms = percentile_of(snapshot, 0.95);
    summary.snapshot_max_ms = maximum_of(snapshot);
    summary.copied_bytes_median = median_of(copied);
    summary.slot_bytes_median = median_of(slot);
    summary.dirty_chunk_ratio_median = median_of(ratio);
    summary.rollback_median_ms = median_of(rollback);
    summary.rollback_p95_ms = percentile_of(rollback, 0.95);
    summary.rollback_max_ms = maximum_of(rollback);
    summary.frame_median_ms = median_of(frame);
    summary.frame_p95_ms = percentile_of(frame, 0.95);
    return summary;
}

std::string format_snapshot_bench_summary(const SnapshotBenchResult& result, const SnapshotBenchSummary& summary) {
    const SnapshotBenchSettings& settings = result.settings;
    return format(
        "workload=%s mode=%s entities=%u threads=%u changed_percent=%u window=%u ring=%u runs=%u ticks=%u "
        "step_median_ms=%.4f snapshot_median_ms=%.4f snapshot_p95_ms=%.4f snapshot_max_ms=%.4f "
        "copied_bytes_median=%.0f slot_bytes_median=%.0f dirty_chunk_ratio_median=%.4f rollback_median_ms=%.4f "
        "rollback_p95_ms=%.4f rollback_max_ms=%.4f frame_median_ms=%.4f frame_p95_ms=%.4f budget_ms=%.3f "
        "carves_after_warmup=%zu merge=%s label=%s contact_order=%s",
        std::string(workload_name(settings.workload)).c_str(), std::string(ecs::snapshot_mode_name(settings.mode)).c_str(),
        settings.entities, settings.threads, settings.changed_percent, settings.rollback_window, settings.ring_capacity,
        settings.runs, settings.measured_ticks, summary.step_median_ms, summary.snapshot_median_ms,
        summary.snapshot_p95_ms, summary.snapshot_max_ms, summary.copied_bytes_median, summary.slot_bytes_median,
        summary.dirty_chunk_ratio_median, summary.rollback_median_ms, summary.rollback_p95_ms, summary.rollback_max_ms,
        summary.frame_median_ms, summary.frame_p95_ms, frame_budget_ms, result.carves_after_warmup,
        core::merge_order_name(core::build_merge_order), strata_label(settings.threads).c_str(),
        core::contact_order_name(core::build_contact_order));
}

std::string format_snapshot_bench_csv(const SnapshotBenchResult& result, const std::string& info_json) {
    std::string out;
    out += "# strata-snapshot-csv format=1\n";
    out += "# snapshot-json: " + snapshot_settings_json(result.settings) + "\n";
    out += "# pool-json: " + snapshot_pool_json(result) + "\n";
    out += "# info-json-begin\n";
    append_commented_lines(out, info_json);
    out += "# info-json-end\n";
    out += "run,tick,entities,step_ms,snapshot_ms,copied_bytes,copied_table_bytes,referenced_bytes,slot_bytes,"
           "copied_columns,referenced_columns,chunks,dirty_chunks,dirty_chunk_ratio,restore_ms,resimulate_ms,"
           "rollback_ms\n";
    for (const SnapshotBenchSample& sample : result.samples) {
        out += format("%u,%u,%zu,%.6f,%.6f,%zu,%zu,%zu,%zu,%u,%u,%u,%u,%.6f,%.6f,%.6f,%.6f\n", sample.run, sample.tick,
                      sample.entities, sample.step_ms, sample.snapshot_ms, sample.copied_bytes,
                      sample.copied_table_bytes, sample.referenced_bytes, sample.slot_bytes, sample.copied_columns,
                      sample.referenced_columns, sample.chunks, sample.dirty_chunks, sample.dirty_chunk_ratio(),
                      sample.restore_ms, sample.resimulate_ms, sample.rollback_ms());
    }
    return out;
}

std::expected<void, std::string> write_snapshot_bench_csv(const std::string& path, const SnapshotBenchResult& result,
                                                          const std::string& info_json) {
    return write_text_file(path, format_snapshot_bench_csv(result, info_json));
}

}
