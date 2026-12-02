#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace strata::app {

struct RunOptions {
    std::string scene;
    bool headless = false;
    std::uint64_t ticks = 0;
    std::uint64_t seed = 0;
    std::uint32_t threads = 1;
    std::uint32_t entities = 0;
    unsigned width = 1280;
    unsigned height = 720;
    std::optional<std::string> dump_frame;
    std::optional<std::string> record;
    std::optional<std::string> replay;
    bool print_hash_requested = false;
    bool print_timing_requested = false;
    std::uint64_t warmup = 0;
    bool ticks_given = false;
    bool seed_given = false;
    bool entities_given = false;
};

std::expected<std::uint64_t, std::string> parse_unsigned_option(std::string_view option, std::string_view text);
std::expected<unsigned, std::string> parse_dimension_option(std::string_view option, std::string_view text);

std::expected<std::uint32_t, std::string> parse_thread_count_option(std::string_view option, std::string_view text);
std::expected<RunOptions, std::string> parse_run_options(std::span<const std::string_view> arguments);

}
