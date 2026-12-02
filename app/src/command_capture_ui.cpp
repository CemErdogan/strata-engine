#include <charconv>
#include <cstdio>
#include <string>

#include "argument_cursor.h"
#include "arguments.h"
#include "commands.h"
#include "exit_codes.h"
#include "strata/baseline/workload_factory.h"
#include "strata/samples_ui/scene_hooks.h"
#include "strata/studio/capture_ui.h"

namespace strata::app {
namespace {

int fail(int code, const std::string& message) {
    std::fprintf(stderr, "strata: %s\n", message.c_str());
    return code;
}

std::expected<studio::CaptureOptions, std::string> parse_capture_options(
    std::span<const std::string_view> arguments) {
    studio::CaptureOptions options;
    ArgumentCursor cursor(arguments);
    bool panel_given = false;
    bool scene_given = false;
    while (!cursor.done()) {
        const std::string_view argument = cursor.next();
        if (argument == "--parameter") {
            auto value = cursor.value_for(argument);
            if (!value) return std::unexpected(value.error());
            const std::size_t split = value->find('=');
            double number = 0.0;
            const bool parsed =
                split != std::string_view::npos && split > 0 &&
                std::from_chars(value->data() + split + 1, value->data() + value->size(), number).ec == std::errc{} &&
                split + 1 < value->size();
            if (!parsed) return std::unexpected("option '--parameter' expects name=number");
            options.parameters.emplace_back(std::string(value->substr(0, split)), number);
        } else if (argument == "--scene" || argument == "--tick" || argument == "--seed" || argument == "--out" ||
            argument == "--width" || argument == "--height" || argument == "--entities" ||
            argument == "--play-mode" || argument == "--shadow-threads" || argument == "--look") {
            auto value = cursor.value_for(argument);
            if (!value) return std::unexpected(value.error());
            if (argument == "--scene") {
                options.scene = std::string(*value);
                scene_given = true;
            } else if (argument == "--out") {
                options.out = std::string(*value);
            } else if (argument == "--look") {
                const auto look = studio::parse_editor_look(*value);
                if (!look) {
                    return std::unexpected("option '--look' accepts " + std::string(studio::editor_look_names));
                }
                options.look = *look;
            } else if (argument == "--play-mode") {
                if (*value != "off" && *value != "on" && *value != "roundtrip") {
                    return std::unexpected("option '--play-mode' accepts off, on or roundtrip");
                }
                options.play_mode = std::string(*value);
            } else if (argument == "--entities") {
                auto parsed = parse_unsigned_option(argument, *value);
                if (!parsed) return std::unexpected(parsed.error());
                if (*parsed == 0 || *parsed > 0xffffffffULL) return std::unexpected("option '--entities' must be between 1 and 4294967295");
                options.entities = static_cast<std::uint32_t>(*parsed);
            } else if (argument == "--shadow-threads") {
                auto parsed = parse_unsigned_option(argument, *value);
                if (!parsed) return std::unexpected(parsed.error());
                if (*parsed == 0 || *parsed > 64) return std::unexpected("option '--shadow-threads' must be between 1 and 64");
                options.shadow_threads = static_cast<std::uint32_t>(*parsed);
            } else if (argument == "--width" || argument == "--height") {
                auto parsed = parse_dimension_option(argument, *value);
                if (!parsed) return std::unexpected(parsed.error());
                (argument == "--width" ? options.width : options.height) = *parsed;
            } else {
                auto parsed = parse_unsigned_option(argument, *value);
                if (!parsed) return std::unexpected(parsed.error());
                (argument == "--tick" ? options.tick : options.seed) = *parsed;
            }
        } else if (argument.starts_with("--")) {
            return std::unexpected("unknown option '" + std::string(argument) + "'");
        } else if (!panel_given) {
            options.panel = std::string(argument);
            panel_given = true;
        } else {
            return std::unexpected("unexpected argument '" + std::string(argument) + "'");
        }
    }
    if (!panel_given) return std::unexpected("missing panel name");
    if (!scene_given) return std::unexpected("missing option '--scene'");
    if (options.out.empty()) return std::unexpected("missing option '--out'");
    return options;
}

}

int run_capture_ui_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog) {
    auto options = parse_capture_options(arguments);
    if (options) {
        options->catalog = &catalog;
        options->hooks = samples_ui::scene_hooks();
    }
    if (!options) {
        return fail(exit_usage, options.error());
    }
    bool known = false;
    for (const std::string_view name : studio::capturable_panels()) {
        known = known || name == options->panel;
    }
    if (!known) {
        return fail(exit_usage, "unknown panel '" + options->panel + "'");
    }
    options->workload_factory = &baseline::create_workload;
    if (auto captured = studio::capture_ui(*options); !captured) {
        return fail(exit_failure, captured.error());
    }
    return exit_ok;
}

}
