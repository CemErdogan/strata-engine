#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <string>

#include "argument_cursor.h"
#include "arguments.h"
#include "commands.h"
#include "exit_codes.h"
#include "strata/core/info_json.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/net/rollback_report.h"
#include "strata/net/rollback_session.h"
#include "strata/sim/result_file.h"

namespace strata::app {
namespace {

struct RollbackOptions {
    net::SessionSettings settings;
    std::string scene = "arena";
    std::uint32_t threads = 1;
    std::string out;
    bool latency_given = false;
    bool jitter_given = false;
    bool loss_given = false;
    bool ticks_given = false;
    bool seed_given = false;
};

std::expected<double, std::string> parse_probability(std::string_view option, std::string_view text) {
    const std::string copy(text);
    char* end = nullptr;
    const double value = std::strtod(copy.c_str(), &end);
    if (copy.empty() || end != copy.c_str() + copy.size() || !(value >= 0.0 && value <= 1.0)) {
        return std::unexpected("option '" + std::string(option) + "' must be a number between 0 and 1");
    }
    return value;
}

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

std::expected<void, std::string> apply_option(RollbackOptions& options, std::string_view option,
                                              std::string_view value) {
    net::SessionSettings& settings = options.settings;
    const auto assign = [&](std::uint32_t& target, std::uint64_t minimum,
                            std::uint64_t maximum) -> std::expected<void, std::string> {
        auto parsed = parse_bounded(option, value, minimum, maximum);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        target = *parsed;
        return {};
    };
    const auto assign_probability = [&](double& target) -> std::expected<void, std::string> {
        auto parsed = parse_probability(option, value);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        target = *parsed;
        return {};
    };
    if (option == "--scene") {
        options.scene = std::string(value);
        return {};
    }
    if (option == "--out") {
        options.out = std::string(value);
        return {};
    }
    if (option == "--threads") {
        auto parsed = parse_thread_count_option(option, value);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        options.threads = *parsed;
        return {};
    }
    if (option == "--seed" || option == "--ticks") {
        auto parsed = parse_unsigned_option(option, value);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        if (option == "--seed") {
            settings.seed = *parsed;
            options.seed_given = true;
        } else {
            if (*parsed == 0) {
                return std::unexpected("option '--ticks' must be at least 1");
            }
            settings.ticks = *parsed;
            options.ticks_given = true;
        }
        return {};
    }
    if (option == "--latency-ms") {
        options.latency_given = true;
        return assign(settings.conditions.latency_ms, 0, net::max_latency_ms);
    }
    if (option == "--jitter-ms") {
        options.jitter_given = true;
        return assign(settings.conditions.jitter_ms, 0, net::max_jitter_ms);
    }
    if (option == "--loss") {
        options.loss_given = true;
        return assign_probability(settings.conditions.loss);
    }
    if (option == "--reorder") return assign_probability(settings.conditions.reorder);
    if (option == "--input-delay") return assign(settings.input_delay, 0, 60);
    if (option == "--window") return assign(settings.rollback_window, 1, net::max_rollback_window);
    if (option == "--hash-interval") return assign(settings.hash_interval, 1, 3600);
    return std::unexpected("unknown option '" + std::string(option) + "'");
}

std::expected<RollbackOptions, std::string> parse_options(std::span<const std::string_view> arguments,
                                                           const sim::SceneCatalog& catalog) {
    RollbackOptions options;
    ArgumentCursor cursor(arguments);
    while (!cursor.done()) {
        const std::string_view argument = cursor.next();
        if (!argument.starts_with("--")) {
            return std::unexpected("unexpected argument '" + std::string(argument) + "'");
        }
        auto value = cursor.value_for(argument);
        if (!value) {
            return std::unexpected(value.error());
        }
        if (auto applied = apply_option(options, argument, *value); !applied) {
            return std::unexpected(applied.error());
        }
    }
    if (!options.latency_given || !options.jitter_given || !options.loss_given || !options.ticks_given ||
        !options.seed_given) {
        return std::unexpected("--latency-ms, --jitter-ms, --loss, --ticks and --seed are required");
    }
    options.settings.scene = catalog.find(options.scene);
    if (options.settings.scene == nullptr) {
        return std::unexpected("unknown scene '" + options.scene + "'");
    }
    options.settings.record_frames = !options.out.empty();
    if (auto valid = net::validate_settings(options.settings); !valid) {
        return std::unexpected(valid.error());
    }
    return options;
}

int exit_code_for(net::SessionStatus status) {
    switch (status) {
    case net::SessionStatus::converged:
        return exit_ok;
    case net::SessionStatus::hash_mismatch:
    case net::SessionStatus::desync_detected:
        return exit_mismatch;
    case net::SessionStatus::running:
    case net::SessionStatus::rollback_window_exceeded:
    case net::SessionStatus::did_not_converge:
        return exit_failure;
    }
    return exit_failure;
}

}

int run_rollback_test_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog) {
    auto options = parse_options(arguments, catalog);
    if (!options) {
        std::fprintf(stderr, "strata: %s\n", options.error().c_str());
        return exit_usage;
    }
    jobs::PoolOptions pool_options;
    pool_options.thread_count = options->threads;
    pool_options.record_timing = false;
    jobs::ThreadPool pool(pool_options);
    auto session = net::RollbackSession::create(options->settings, &pool);
    if (!session) {
        std::fprintf(stderr, "strata: %s\n", session.error().c_str());
        return exit_usage;
    }
    const net::SessionResult result = (*session)->run();
    if (!options->out.empty()) {
        const std::string csv = net::format_rollback_csv(options->settings, result, options->threads, core::info_json());
        if (auto written = sim::write_text_file(options->out, csv); !written) {
            std::fprintf(stderr, "strata: %s\n", written.error().c_str());
            return exit_failure;
        }
    }
    std::printf("%s\n", net::format_rollback_summary(options->settings, result).c_str());
    return exit_code_for(result.status);
}

}
