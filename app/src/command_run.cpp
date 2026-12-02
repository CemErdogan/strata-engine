#include <cstdio>
#include <string>

#include "arguments.h"
#include "commands.h"
#include "exit_codes.h"
#include "strata/core/sample_window.h"
#include "strata/core/stopwatch.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/render/frame_target.h"
#include "strata/render/camera.h"
#include "strata/render/png_writer.h"
#include "strata/render/scene_renderer.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/recording.h"
#include "strata/sim/scene_run.h"

namespace strata::app {
namespace {

int fail(int code, const std::string& message) {
    std::fprintf(stderr, "strata: %s\n", message.c_str());
    return code;
}

render::Rgba to_render_color(sim::Color8 color) {
    return render::Rgba{color.r, color.g, color.b, color.a};
}

constexpr float frame_margin_fraction = 0.04F;

int dump_frame(const sim::SceneDefinition& scene, const sim::SceneState& state, const RunOptions& options) {
    render::FrameTarget target(options.width, options.height);
    if (auto cleared = target.clear(to_render_color(scene.background)); !cleared) {
        return fail(exit_failure, cleared.error());
    }
    const sim::WorldExtent extent = sim::scene_extent(scene, state);
    const render::Camera camera =
        render::fit_camera(extent.width, extent.height, options.width, options.height, frame_margin_fraction);
    sim::DrawList list;
    sim::collect_scene_draw_list(scene, state, render::visible_world(camera, options.width, options.height), list);
    render::SceneRenderer renderer;
    if (auto drawn = renderer.draw(target, list, camera, render::SceneDrawOptions{}); !drawn) {
        return fail(exit_failure, drawn.error());
    }
    auto image = target.read_back();
    if (!image) {
        return fail(exit_failure, image.error());
    }
    if (auto written = render::write_png(*options.dump_frame, *image); !written) {
        return fail(exit_failure, written.error());
    }
    return exit_ok;
}

}

namespace {

jobs::ThreadPool make_run_pool(std::uint32_t threads) {
    jobs::PoolOptions pool_options;
    pool_options.thread_count = threads;
    pool_options.record_timing = false;
    return jobs::ThreadPool(pool_options);
}

void print_hash_line(std::uint64_t hash) {
    std::printf("state_hash=%016llx\n", static_cast<unsigned long long>(hash));
}

void run_timed_steps(const sim::SceneDefinition& scene, sim::SceneState& state, const RunOptions& options) {
    const std::uint64_t measured = options.ticks > options.warmup ? options.ticks - options.warmup : 0;
    core::SampleWindow samples(measured > 0 ? static_cast<std::size_t>(measured) : 1);
    sim::ensure_simulation(scene, state);
    for (std::uint64_t tick = 0; tick < options.ticks; ++tick) {
        const core::Stopwatch stopwatch;
        sim::run_fixed_steps(scene, state, 1);
        const double elapsed = stopwatch.elapsed_ms();
        if (tick >= options.warmup) {
            samples.push(elapsed);
        }
    }
    const core::SampleSummary summary = samples.summary();
    std::printf("tick_ms warmup=%llu count=%zu mean=%.4f p50=%.4f p95=%.4f p99=%.4f max=%.4f\n",
                static_cast<unsigned long long>(options.warmup), summary.count, summary.mean, summary.p50,
                summary.p95, summary.p99, summary.max);
}

int run_replay(const RunOptions& options, const sim::SceneCatalog& catalog) {
    auto recording = sim::load_recording(*options.replay);
    if (!recording) {
        return fail(exit_failure, recording.error());
    }
    if (auto identity = sim::check_recording_identity(*recording); !identity) {
        return fail(exit_failure, identity.error());
    }
    if (const auto warning = sim::recording_identity_warning(*recording)) {
        std::fprintf(stderr, "strata: warning: %s\n", warning->c_str());
    }
    jobs::ThreadPool pool = make_run_pool(options.threads);
    auto comparison = sim::replay_recording(catalog, *recording, &pool);
    if (!comparison) {
        return fail(exit_failure, comparison.error());
    }
    std::printf("replay=%s scene=%s seed=%llu entities=%u ticks=%llu threads=%u compared=%llu",
                options.replay->c_str(), recording->scene.c_str(), static_cast<unsigned long long>(recording->seed),
                recording->entity_count, static_cast<unsigned long long>(recording->tick_count()), options.threads,
                static_cast<unsigned long long>(comparison->ticks_compared));
    if (comparison->divergence) {
        const sim::Divergence& divergence = *comparison->divergence;
        std::printf(" result=diverged first_diverging_tick=%llu expected=%016llx actual=%016llx\n",
                    static_cast<unsigned long long>(divergence.tick),
                    static_cast<unsigned long long>(divergence.expected),
                    static_cast<unsigned long long>(divergence.actual));
        return exit_mismatch;
    }
    std::printf(" result=identical\n");
    if (options.print_hash_requested) {
        print_hash_line(comparison->final_hash);
    }
    return exit_ok;
}

}

int run_run_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog) {
    auto options = parse_run_options(arguments);
    if (!options) {
        return fail(exit_usage, options.error());
    }
    if (options->replay) {
        return run_replay(*options, catalog);
    }
    const sim::SceneDefinition* scene = catalog.find(options->scene);
    if (scene == nullptr) {
        return fail(exit_usage, "unknown scene '" + options->scene + "'");
    }
    if (!options->headless) {
        return fail(exit_not_implemented, "windowed run is not implemented yet; pass --headless");
    }
    jobs::ThreadPool pool = make_run_pool(options->threads);
    sim::SceneState state;
    state.seed = options->seed;
    state.threads = options->threads;
    state.pool = &pool;
    state.entity_count = options->entities;
    if (options->record) {
        sim::Recording recording = sim::begin_recording(*scene, state);
        for (std::uint64_t tick = 0; tick < options->ticks; ++tick) {
            sim::record_tick(*scene, state, recording);
        }
        if (auto saved = sim::save_recording(*options->record, recording); !saved) {
            return fail(exit_failure, saved.error());
        }
    } else if (options->print_timing_requested) {
        run_timed_steps(*scene, state, *options);
    } else {
        sim::run_fixed_steps(*scene, state, options->ticks);
    }
    if (options->dump_frame) {
        if (const int code = dump_frame(*scene, state, *options); code != exit_ok) {
            return code;
        }
    }
    std::printf("scene=%s ticks=%llu seed=%llu threads=%u entities=%zu\n", options->scene.c_str(),
                static_cast<unsigned long long>(state.tick), static_cast<unsigned long long>(state.seed),
                state.threads, sim::scene_entity_count(state).value_or(0));
    if (options->record) {
        std::printf("recorded=%s ticks=%llu\n", options->record->c_str(), static_cast<unsigned long long>(state.tick));
    }
    if (scene->describe != nullptr && state.simulation) {
        std::string report;
        scene->describe(*state.simulation, report);
        std::printf("%s\n", report.c_str());
    }
    if (options->print_hash_requested) {
        print_hash_line(sim::scene_state_hash(state).value_or(0));
    }
    return exit_ok;
}

}
