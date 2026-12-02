#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

#include "argument_cursor.h"
#include "arguments.h"
#include "commands.h"
#include "exit_codes.h"
#include "strata/baseline/workload_factory.h"
#include "strata/samples_ui/scene_hooks.h"
#include "strata/jobs/scheduler.h"
#include "strata/studio/studio_session.h"

namespace strata::app {
namespace {

int fail(int code, const std::string& message) {
    std::fprintf(stderr, "strata: %s\n", message.c_str());
    return code;
}

std::expected<studio::StudioOptions, std::string> parse_studio_options(
    std::span<const std::string_view> arguments) {
    studio::StudioOptions options;
    ArgumentCursor cursor(arguments);
    bool scene_given = false;
    while (!cursor.done()) {
        const std::string_view argument = cursor.next();
        if (argument == "--no-vsync") {
            options.vsync = false;
        } else if (argument == "--seed" || argument == "--threads" || argument == "--exit-after-frames" ||
                   argument == "--entities" || argument == "--width" || argument == "--height" ||
                   argument == "--layout" || argument == "--shadow-threads" || argument == "--look") {
            auto value = cursor.value_for(argument);
            if (!value) return std::unexpected(value.error());
            if (argument == "--layout") {
                if (*value != "default") {
                    return std::unexpected("option '--layout' accepts only 'default'");
                }
                options.force_default_layout = true;
            } else if (argument == "--look") {
                const auto look = studio::parse_editor_look(*value);
                if (!look) {
                    return std::unexpected("option '--look' accepts " + std::string(studio::editor_look_names));
                }
                options.look = *look;
            } else if (argument == "--width" || argument == "--height") {
                auto parsed = parse_dimension_option(argument, *value);
                if (!parsed) return std::unexpected(parsed.error());
                (argument == "--width" ? options.width : options.height) = *parsed;
            } else {
                auto parsed = parse_unsigned_option(argument, *value);
                if (!parsed) return std::unexpected(parsed.error());
                if (argument == "--seed") {
                    options.seed = *parsed;
                } else if (argument == "--entities") {
                    if (*parsed == 0 || *parsed > std::numeric_limits<std::uint32_t>::max()) {
                        return std::unexpected("option '--entities' must be between 1 and 4294967295");
                    }
                    options.entities = static_cast<std::uint32_t>(*parsed);
                } else if (argument == "--shadow-threads") {
                    if (*parsed == 0 || *parsed > jobs::Scheduler::max_thread_count) {
                        return std::unexpected("option '--shadow-threads' must be between 1 and " +
                                               std::to_string(jobs::Scheduler::max_thread_count));
                    }
                    options.shadow_threads = static_cast<std::uint32_t>(*parsed);
                } else if (argument == "--exit-after-frames") {
                    options.exit_after_frames = *parsed;
                } else {
                    if (*parsed == 0 || *parsed > jobs::Scheduler::max_thread_count) {
                        return std::unexpected("option '--threads' must be between 1 and " +
                                               std::to_string(jobs::Scheduler::max_thread_count));
                    }
                    options.threads = static_cast<std::uint32_t>(*parsed);
                }
            }
        } else if (argument.starts_with("--")) {
            return std::unexpected("unknown option '" + std::string(argument) + "'");
        } else if (!scene_given) {
            options.scene = std::string(argument);
            scene_given = true;
        } else {
            return std::unexpected("unexpected argument '" + std::string(argument) + "'");
        }
    }
    return options;
}

void print_summary(const char* name, const core::SampleSummary& summary) {
    std::printf("%s count=%zu mean=%.3f p50=%.3f p95=%.3f p99=%.3f max=%.3f\n", name, summary.count, summary.mean,
                summary.p50, summary.p95, summary.p99, summary.max);
}

void print_studio_report(const studio::StudioReport& report, const std::string& scene) {
    std::printf("layout=%s frames=%llu frame_ms count=%zu mean=%.3f p50=%.3f p95=%.3f p99=%.3f max=%.3f\n",
                report.layout_restored ? "restored" : "default", static_cast<unsigned long long>(report.frames),
                report.frame_ms.count, report.frame_ms.mean, report.frame_ms.p50, report.frame_ms.p95,
                report.frame_ms.p99, report.frame_ms.max);
    if (report.layout_outdated) {
        std::printf("layout_note=the saved layout belonged to another panel set and was replaced by the default\n");
    }
    const char* throttle_text = report.throttle == studio::ThrottleKind::vsync     ? "vsync"
                                : report.throttle == studio::ThrottleKind::limiter ? "limiter"
                                                                                    : "none";
    std::printf("throttle=%s%s vsync_interval_ms=%.2f display=\"%s\" reason=\"%s\"\n", throttle_text,
                !report.throttle_lost_during_run                  ? ""
                : report.throttle == studio::ThrottleKind::vsync ? " (left vsync during the run and returned)"
                                                                 : " (switched from vsync during the run)",
                report.vsync_interval_ms, report.display_description.c_str(), report.throttle_reason.c_str());
    std::printf("run scene=%s entities=%zu threads=%u vsync=%s ticks=%llu warmup_frames_excluded=%llu\n",
                scene.c_str(), report.entities, report.threads, report.vsync ? "on" : "off",
                static_cast<unsigned long long>(report.ticks), static_cast<unsigned long long>(report.warmup_frames));
    if (report.session.active) {
        std::printf("session frames=%llu rollbacks=%llu resimulated_ticks=%llu mean_resimulated=%.2f max_resimulated=%llu "
                    "stalls=%llu desync=%s hash_peer0=%016llx hash_peer1=%016llx\n",
                    static_cast<unsigned long long>(report.session.frames),
                    static_cast<unsigned long long>(report.session.rollbacks),
                    static_cast<unsigned long long>(report.session.resimulated_ticks), report.session.mean_resimulated,
                    static_cast<unsigned long long>(report.session.max_resimulated),
                    static_cast<unsigned long long>(report.session.stalls), report.session.desync ? "yes" : "none",
                    static_cast<unsigned long long>(report.session.hash_first),
                    static_cast<unsigned long long>(report.session.hash_second));
    }
    const double mean_fps = report.frame_ms.mean > 0.0 ? 1000.0 / report.frame_ms.mean : 0.0;
    std::printf("fps mean=%.1f p95_frame=%.1f p99_frame=%.1f\n", mean_fps,
                report.frame_ms.p95 > 0.0 ? 1000.0 / report.frame_ms.p95 : 0.0,
                report.frame_ms.p99 > 0.0 ? 1000.0 / report.frame_ms.p99 : 0.0);
    print_summary("tick_ms(last600)", report.tick_ms);
    print_summary("sim_ms(per_frame)", report.sim_ms);
    print_summary("extract_ms", report.extract_ms);
    print_summary("build_ms", report.build_ms);
    print_summary("submit_ms", report.submit_ms);
    print_summary("ui_ms", report.ui_ms);
    print_summary("present_ms", report.present_ms);
}

}

int run_studio_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog) {
    auto options = parse_studio_options(arguments);
    if (!options) {
        return fail(exit_usage, options.error());
    }
    options->workload_factory = &baseline::create_workload;
    options->catalog = &catalog;
    options->hooks = samples_ui::scene_hooks();
    auto report = studio::run_studio(*options);
    if (!report) {
        return fail(exit_failure, report.error());
    }
    print_studio_report(*report, options->scene);
    return exit_ok;
}

}
