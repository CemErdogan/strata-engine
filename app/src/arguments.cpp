#include "arguments.h"

#include "argument_cursor.h"
#include "strata/jobs/scheduler.h"

#include <charconv>
#include <string>
#include <system_error>

namespace strata::app {
namespace {

template <typename Integer>
std::expected<Integer, std::string> parse_integer(std::string_view option, std::string_view text) {
    Integer value{};
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    if (text.empty() || result.ec != std::errc() || result.ptr != end) {
        return std::unexpected("option '" + std::string(option) + "' expects a non-negative integer, got '" +
                               std::string(text) + "'");
    }
    return value;
}

std::expected<unsigned, std::string> parse_dimension(std::string_view option, std::string_view text) {
    constexpr unsigned max_dimension = 16384;
    auto value = parse_integer<unsigned>(option, text);
    if (!value) {
        return value;
    }
    if (*value == 0 || *value > max_dimension) {
        return std::unexpected("option '" + std::string(option) + "' must be between 1 and 16384");
    }
    return value;
}

std::expected<std::uint32_t, std::string> parse_thread_count(std::string_view option, std::string_view text) {
    auto parsed = parse_integer<std::uint32_t>(option, text);
    if (!parsed) return std::unexpected(parsed.error());
    if (*parsed == 0 || *parsed > jobs::Scheduler::max_thread_count) {
        return std::unexpected("option '" + std::string(option) + "' must be between 1 and " +
                               std::to_string(jobs::Scheduler::max_thread_count));
    }
    return parsed;
}

std::expected<void, std::string> validate_replay_options(const RunOptions& options) {
    if (!options.scene.empty()) {
        return std::unexpected("--replay takes the scene from the recording; do not name a scene");
    }
    if (options.ticks_given || options.seed_given || options.entities_given) {
        return std::unexpected("--replay takes ticks, seed and entities from the recording");
    }
    if (options.record) {
        return std::unexpected("--record and --replay cannot be combined");
    }
    return {};
}

std::expected<void, std::string> apply_valued_option(RunOptions& options, std::string_view option,
                                                     std::string_view value) {
    if (option == "--ticks") {
        auto parsed = parse_integer<std::uint64_t>(option, value);
        if (!parsed) return std::unexpected(parsed.error());
        options.ticks = *parsed;
        options.ticks_given = true;
    } else if (option == "--seed") {
        auto parsed = parse_integer<std::uint64_t>(option, value);
        if (!parsed) return std::unexpected(parsed.error());
        options.seed = *parsed;
        options.seed_given = true;
    } else if (option == "--threads") {
        auto parsed = parse_thread_count(option, value);
        if (!parsed) return std::unexpected(parsed.error());
        options.threads = *parsed;
    } else if (option == "--entities") {
        auto parsed = parse_integer<std::uint32_t>(option, value);
        if (!parsed) return std::unexpected(parsed.error());
        if (*parsed == 0) return std::unexpected("option '--entities' must be at least 1");
        options.entities = *parsed;
        options.entities_given = true;
    } else if (option == "--warmup") {
        auto parsed = parse_integer<std::uint64_t>(option, value);
        if (!parsed) return std::unexpected(parsed.error());
        options.warmup = *parsed;
    } else if (option == "--width") {
        auto parsed = parse_dimension(option, value);
        if (!parsed) return std::unexpected(parsed.error());
        options.width = *parsed;
    } else if (option == "--height") {
        auto parsed = parse_dimension(option, value);
        if (!parsed) return std::unexpected(parsed.error());
        options.height = *parsed;
    } else if (option == "--dump-frame") {
        options.dump_frame = std::string(value);
    } else if (option == "--record") {
        options.record = std::string(value);
    } else if (option == "--replay") {
        options.replay = std::string(value);
    } else {
        return std::unexpected("unknown option '" + std::string(option) + "'");
    }
    return {};
}

bool is_valued_option(std::string_view option) {
    return option == "--ticks" || option == "--seed" || option == "--threads" || option == "--entities" || option == "--width" ||
           option == "--warmup" ||
           option == "--height" || option == "--dump-frame" || option == "--record" || option == "--replay";
}

}

std::expected<std::uint64_t, std::string> parse_unsigned_option(std::string_view option, std::string_view text) {
    return parse_integer<std::uint64_t>(option, text);
}

std::expected<unsigned, std::string> parse_dimension_option(std::string_view option, std::string_view text) {
    return parse_dimension(option, text);
}

std::expected<std::uint32_t, std::string> parse_thread_count_option(std::string_view option, std::string_view text) {
    return parse_thread_count(option, text);
}

std::expected<RunOptions, std::string> parse_run_options(std::span<const std::string_view> arguments) {
    RunOptions options;
    ArgumentCursor cursor(arguments);
    while (!cursor.done()) {
        const std::string_view argument = cursor.next();
        if (argument == "--headless") {
            options.headless = true;
        } else if (argument == "--print-hash") {
            options.print_hash_requested = true;
        } else if (argument == "--print-timing") {
            options.print_timing_requested = true;
        } else if (is_valued_option(argument)) {
            auto value = cursor.value_for(argument);
            if (!value) return std::unexpected(value.error());
            if (auto applied = apply_valued_option(options, argument, *value); !applied) {
                return std::unexpected(applied.error());
            }
        } else if (argument.starts_with("--")) {
            return std::unexpected("unknown option '" + std::string(argument) + "'");
        } else if (options.scene.empty()) {
            options.scene = std::string(argument);
        } else {
            return std::unexpected("unexpected argument '" + std::string(argument) + "'");
        }
    }
    if (options.replay) {
        if (auto valid = validate_replay_options(options); !valid) {
            return std::unexpected(valid.error());
        }
        options.headless = true;
        return options;
    }
    if (options.scene.empty()) {
        return std::unexpected("missing scene name");
    }
    return options;
}

}
