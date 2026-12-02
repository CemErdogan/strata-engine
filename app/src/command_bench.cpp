#include <cstdint>
#include <cstdio>
#include <expected>
#include <optional>
#include <string>

#include "argument_cursor.h"
#include "arguments.h"
#include "commands.h"
#include "exit_codes.h"
#include "strata/baseline/workload_factory.h"
#include "strata/core/info_json.h"
#include "strata/jobs/scheduler.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/bench_runner.h"

namespace strata::app {
namespace {

struct BenchOptions {
    sim::BenchSettings settings;
    std::string workload_text;
    std::string architecture_text;
    std::string iteration_text;
    std::string out;
};

std::expected<std::uint32_t, std::string> parse_count(std::string_view option, std::string_view text,
                                                      std::uint32_t minimum) {
    auto parsed = parse_unsigned_option(option, text);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    if (*parsed < minimum || *parsed > 0xffffffffULL) {
        return std::unexpected("option '" + std::string(option) + "' is out of range");
    }
    return static_cast<std::uint32_t>(*parsed);
}

std::expected<void, std::string> apply_option(BenchOptions& options, std::string_view option, std::string_view value) {
    sim::BenchSettings& settings = options.settings;
    const auto assign = [&](std::uint32_t& target, std::uint32_t minimum) -> std::expected<void, std::string> {
        auto parsed = parse_count(option, value, minimum);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        target = *parsed;
        return {};
    };
    if (option == "--arch") {
        options.architecture_text = std::string(value);
        return {};
    }
    if (option == "--heap") {
        const auto heap_order = sim::parse_heap_order(value);
        if (!heap_order) {
            return std::unexpected("--heap must be one of sequential, shuffled");
        }
        settings.heap_order = *heap_order;
        return {};
    }
    if (option == "--iteration") {
        options.iteration_text = std::string(value);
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
    if (option == "--entities") return assign(settings.entities, 1);
    if (option == "--threads") {
        auto parsed = parse_count(option, value, 1);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        if (*parsed > jobs::Scheduler::max_thread_count) {
            return std::unexpected("option '--threads' must be between 1 and " +
                                   std::to_string(jobs::Scheduler::max_thread_count));
        }
        settings.threads = *parsed;
        return {};
    }
    if (option == "--warmup") return assign(settings.warmup_ticks, 0);
    if (option == "--ticks") return assign(settings.measured_ticks, 1);
    if (option == "--runs") return assign(settings.runs, 1);
    return std::unexpected("unknown option '" + std::string(option) + "'");
}

std::expected<void, std::string> resolve_iteration(BenchOptions& options) {
    if (options.iteration_text.empty()) {
        return {};
    }
    sim::BenchSettings& settings = options.settings;
    const auto iteration = sim::parse_iteration(settings.architecture, options.iteration_text);
    if (!iteration) {
        switch (settings.architecture) {
        case sim::Architecture::entt:
            return std::unexpected("--iteration must be one of view, group for --arch entt");
        case sim::Architecture::strata:
            return std::unexpected("--iteration must be one of split, fused for --arch strata");
        case sim::Architecture::oop:
            break;
        }
        return std::unexpected("--iteration applies to --arch entt and --arch strata only");
    }
    if (!sim::iteration_supported(settings.architecture, settings.workload, *iteration)) {
        return std::unexpected("--iteration " + options.iteration_text + " applies to W2 only");
    }
    settings.iteration = *iteration;
    return {};
}

std::expected<BenchOptions, std::string> parse_bench_options(std::span<const std::string_view> arguments) {
    BenchOptions options;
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
    const auto architecture = sim::parse_architecture(options.architecture_text);
    if (!architecture) {
        return std::unexpected("--arch must be one of oop, entt, strata");
    }
    options.settings.architecture = *architecture;
    if (options.settings.heap_order == sim::HeapOrder::shuffled && *architecture != sim::Architecture::oop) {
        return std::unexpected("--heap shuffled applies to --arch oop only");
    }
    if (auto iteration = resolve_iteration(options); !iteration) {
        return std::unexpected(iteration.error());
    }
    if (options.settings.entities == 0) {
        return std::unexpected("--entities is required");
    }
    if (options.settings.measured_ticks == 0) {
        return std::unexpected("--ticks is required");
    }
    if (options.out.empty()) {
        return std::unexpected("--out is required");
    }
    return options;
}

}

int run_bench_command(std::span<const std::string_view> arguments) {
    auto options = parse_bench_options(arguments);
    if (!options) {
        std::fprintf(stderr, "strata: %s\n", options.error().c_str());
        return exit_usage;
    }
    jobs::ThreadPool pool(sim::bench_pool_options(options->settings.threads));
    auto result = sim::run_bench(options->settings, &baseline::create_workload, pool);
    if (!result) {
        std::fprintf(stderr, "strata: %s\n", result.error().c_str());
        return exit_failure;
    }
    if (auto written = sim::write_bench_csv(options->out, *result, core::info_json()); !written) {
        std::fprintf(stderr, "strata: %s\n", written.error().c_str());
        return exit_failure;
    }
    const sim::BenchSummary summary = sim::summarize_bench(*result);
    std::printf("%s\n", sim::format_bench_summary(*result, summary).c_str());
    return exit_ok;
}

}
