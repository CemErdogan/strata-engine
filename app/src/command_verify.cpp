#include <cstdint>
#include <cstdio>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "argument_cursor.h"
#include "arguments.h"
#include "commands.h"
#include "exit_codes.h"
#include "strata/core/merge_order.h"
#include "strata/core/stopwatch.h"

namespace strata::app {
namespace {

struct VerifyOptions {
    std::string scene;
    std::uint64_t ticks = 0;
    std::uint64_t seed_count = 0;
    std::uint64_t first_seed = 1;
    std::uint32_t entities = 0;
    std::vector<std::uint32_t> threads;
    std::string threads_text;
};

int fail(int code, const std::string& message) {
    std::fprintf(stderr, "strata: %s\n", message.c_str());
    return code;
}

std::expected<std::vector<std::uint32_t>, std::string> parse_thread_list(std::string_view text) {
    std::vector<std::uint32_t> counts;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t comma = text.find(',', start);
        const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
        auto parsed = parse_thread_count_option("--threads", text.substr(start, end - start));
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        counts.push_back(*parsed);
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return counts;
}

std::expected<void, std::string> apply_option(VerifyOptions& options, std::string_view option, std::string_view value) {
    if (option == "--threads") {
        auto parsed = parse_thread_list(value);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        options.threads = *parsed;
        options.threads_text = std::string(value);
        return {};
    }
    auto parsed = parse_unsigned_option(option, value);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    if (option == "--ticks") {
        options.ticks = *parsed;
    } else if (option == "--seeds") {
        options.seed_count = *parsed;
    } else if (option == "--first-seed") {
        options.first_seed = *parsed;
    } else if (option == "--entities") {
        if (*parsed == 0 || *parsed > 0xffffffffULL) {
            return std::unexpected("option '--entities' must be between 1 and 4294967295");
        }
        options.entities = static_cast<std::uint32_t>(*parsed);
    } else {
        return std::unexpected("unknown option '" + std::string(option) + "'");
    }
    return {};
}

std::expected<VerifyOptions, std::string> parse_verify_options(std::span<const std::string_view> arguments) {
    VerifyOptions options;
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
        } else if (options.scene.empty()) {
            options.scene = std::string(argument);
        } else {
            return std::unexpected("unexpected argument '" + std::string(argument) + "'");
        }
    }
    if (options.scene.empty()) {
        return std::unexpected("missing scene name");
    }
    if (options.ticks == 0) {
        return std::unexpected("--ticks is required and must be at least 1");
    }
    if (options.seed_count == 0) {
        return std::unexpected("--seeds is required and must be at least 1");
    }
    if (options.threads.empty()) {
        return std::unexpected("--threads is required, for example --threads 1,2,4,8,14");
    }
    return options;
}

void print_seed_line(const VerifyOptions& options, const sim::DeterminismVerifier::SeedResult& result) {
    std::printf("seed=%llu ticks=%llu threads=%s", static_cast<unsigned long long>(result.seed),
                static_cast<unsigned long long>(options.ticks), options.threads_text.c_str());
    if (result.divergence) {
        std::printf(" result=diverged diverging_threads=%u first_diverging_tick=%llu expected=%016llx actual=%016llx\n",
                    result.diverging_threads, static_cast<unsigned long long>(result.divergence->tick),
                    static_cast<unsigned long long>(result.divergence->expected),
                    static_cast<unsigned long long>(result.divergence->actual));
    } else {
        std::printf(" result=identical final_hash=%016llx\n", static_cast<unsigned long long>(result.final_hash));
    }
    std::fflush(stdout);
}

}

int run_verify_determinism_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog,
                                   const sim::TickPerturbation& perturbation) {
    auto options = parse_verify_options(arguments);
    if (!options) {
        return fail(exit_usage, options.error());
    }
    const sim::SceneDefinition* scene = catalog.find(options->scene);
    if (scene == nullptr) {
        return fail(exit_usage, "unknown scene '" + options->scene + "'");
    }
    const core::Stopwatch stopwatch;
    sim::DeterminismVerifier verifier(options->threads, perturbation);
    std::optional<sim::DeterminismVerifier::SeedResult> first_mismatch;
    for (std::uint64_t index = 0; index < options->seed_count; ++index) {
        sim::SceneRunSpec spec;
        spec.scene = scene;
        spec.seed = options->first_seed + index;
        spec.entity_count = options->entities;
        const sim::DeterminismVerifier::SeedResult result = verifier.verify_seed(spec, options->ticks);
        print_seed_line(*options, result);
        if (result.divergence && !first_mismatch) {
            first_mismatch = result;
        }
    }
    const std::uint32_t entities = options->entities != 0 ? options->entities : scene->default_entity_count;
    std::printf("verdict=%s scene=%s entities=%u seeds=%llu ticks=%llu threads=%s merge=%s contact_order=%s wall_ms=%.1f",
                first_mismatch ? "diverged" : "identical", options->scene.c_str(), entities,
                static_cast<unsigned long long>(options->seed_count), static_cast<unsigned long long>(options->ticks),
                options->threads_text.c_str(), core::merge_order_name(core::build_merge_order),
                core::contact_order_name(core::build_contact_order), stopwatch.elapsed_ms());
    if (first_mismatch) {
        std::printf(" first_diverging_seed=%llu first_diverging_threads=%u first_diverging_tick=%llu\n",
                    static_cast<unsigned long long>(first_mismatch->seed), first_mismatch->diverging_threads,
                    static_cast<unsigned long long>(first_mismatch->divergence->tick));
        return exit_mismatch;
    }
    std::printf("\n");
    return exit_ok;
}

}
