#include <cstdint>
#include <cstdio>
#include <expected>
#include <string>

#include "argument_cursor.h"
#include "arguments.h"
#include "commands.h"
#include "exit_codes.h"
#include "strata/core/info_json.h"
#include "strata/jobs/scheduler.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/bench_runner.h"
#include "strata/sim/snapshot_bench.h"

namespace strata::app {
namespace {

constexpr std::uint32_t default_warmup_ticks = 300;
constexpr std::uint32_t default_measured_ticks = 3000;

struct SnapshotBenchOptions {
    sim::SnapshotBenchSettings settings;
    std::string workload_text;
    std::string mode_text;
    std::string out;
};

std::expected<std::uint32_t, std::string> parse_bounded(std::string_view option, std::string_view text,
                                                        std::uint64_t minimum, std::uint64_t maximum) {
    auto parsed = parse_unsigned_option(option, text);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    if (*parsed < minimum || *parsed > maximum) {
        return std::unexpected("option '" + std::string(option) + "' must be between " + std::to_string(minimum) +
                               " and " + std::to_string(maximum));
    }
    return static_cast<std::uint32_t>(*parsed);
}

std::expected<void, std::string> apply_option(SnapshotBenchOptions& options, std::string_view option,
                                              std::string_view value) {
    sim::SnapshotBenchSettings& settings = options.settings;
    const auto assign = [&](std::uint32_t& target, std::uint64_t minimum,
                            std::uint64_t maximum) -> std::expected<void, std::string> {
        auto parsed = parse_bounded(option, value, minimum, maximum);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        target = *parsed;
        return {};
    };
    if (option == "--mode") {
        options.mode_text = std::string(value);
        return {};
    }
    if (option == "--out") {
        options.out = std::string(value);
        return {};
    }
    if (option == "--seed") {
        auto parsed = parse_unsigned_option(option, value);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        settings.seed = *parsed;
        return {};
    }
    constexpr std::uint64_t count_limit = 0xffffffffULL;
    if (option == "--entities") return assign(settings.entities, 1, count_limit);
    if (option == "--threads") return assign(settings.threads, 1, jobs::Scheduler::max_thread_count);
    if (option == "--warmup") return assign(settings.warmup_ticks, 0, count_limit);
    if (option == "--ticks") return assign(settings.measured_ticks, 1, count_limit);
    if (option == "--runs") return assign(settings.runs, 1, count_limit);
    if (option == "--changed-percent") return assign(settings.changed_percent, 1, 100);
    if (option == "--window") return assign(settings.rollback_window, 0, sim::max_rollback_window);
    if (option == "--ring") return assign(settings.ring_capacity, 1, sim::max_rollback_window + 1);
    return std::unexpected("unknown option '" + std::string(option) + "'");
}

std::expected<SnapshotBenchOptions, std::string> parse_options(std::span<const std::string_view> arguments) {
    SnapshotBenchOptions options;
    options.settings.warmup_ticks = default_warmup_ticks;
    options.settings.measured_ticks = default_measured_ticks;
    ArgumentCursor cursor(arguments);
    while (!cursor.done()) {
        const std::string_view argument = cursor.next();
        if (argument.starts_with("--")) {
            auto value = cursor.value_for(argument);
            if (!value) {
                return std::unexpected(value.error());
            }
            if (auto applied = apply_option(options, argument, *value); !applied) {
                return std::unexpected(applied.error());
            }
        } else if (options.workload_text.empty()) {
            options.workload_text = std::string(argument);
        } else {
            return std::unexpected("unexpected argument '" + std::string(argument) + "'");
        }
    }
    const auto workload = sim::parse_workload(options.workload_text);
    if (!workload) {
        return std::unexpected("unknown workload '" + options.workload_text + "' (expected W1, W2, W3 or W4)");
    }
    options.settings.workload = *workload;
    const auto mode = ecs::parse_snapshot_mode(options.mode_text);
    if (!mode) {
        return std::unexpected("--mode must be full or dirty");
    }
    options.settings.mode = *mode;
    if (options.settings.entities == 0) {
        return std::unexpected("--entities is required");
    }
    if (options.out.empty()) {
        return std::unexpected("--out is required");
    }
    if (options.settings.ring_capacity <= options.settings.rollback_window) {
        return std::unexpected("--ring must be larger than --window");
    }
    if (options.settings.warmup_ticks < options.settings.rollback_window) {
        return std::unexpected("--warmup must be at least --window");
    }
    return options;
}

}

int run_snapshot_bench_command(std::span<const std::string_view> arguments) {
    auto options = parse_options(arguments);
    if (!options) {
        std::fprintf(stderr, "strata: %s\n", options.error().c_str());
        return exit_usage;
    }
    jobs::ThreadPool pool(sim::bench_pool_options(options->settings.threads));
    auto result = sim::run_snapshot_bench(options->settings, pool);
    if (!result) {
        std::fprintf(stderr, "strata: %s\n", result.error().c_str());
        return exit_failure;
    }
    if (auto written = sim::write_snapshot_bench_csv(options->out, *result, core::info_json()); !written) {
        std::fprintf(stderr, "strata: %s\n", written.error().c_str());
        return exit_failure;
    }
    const sim::SnapshotBenchSummary summary = sim::summarize_snapshot_bench(*result);
    std::printf("%s\n", sim::format_snapshot_bench_summary(*result, summary).c_str());
    return exit_ok;
}

}
