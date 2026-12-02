#include "strata/studio/studio_session.h"

#include <SFML/Graphics/Color.hpp>
#include <SFML/Graphics/RenderWindow.hpp>
#include <SFML/System/Time.hpp>
#include <SFML/Window/Event.hpp>
#include <imgui-SFML.h>
#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
#include <vector>

#include "editor.h"
#include "editor_model.h"
#include "frame_pacing.h"
#include "imgui_setup.h"
#include "strata/core/stopwatch.h"

namespace strata::studio {
namespace {

constexpr const char* layout_file = "imgui.ini";
constexpr double minimum_delta_seconds = 1.0e-4;
constexpr std::uint64_t warmup_frames = 60;
constexpr std::size_t report_window_capacity = 1U << 16;

struct FrameWindows {
    core::SampleWindow frame{report_window_capacity};
    core::SampleWindow sim{report_window_capacity};
    core::SampleWindow extract{report_window_capacity};
    core::SampleWindow build{report_window_capacity};
    core::SampleWindow submit{report_window_capacity};
    core::SampleWindow ui{report_window_capacity};
    core::SampleWindow present{report_window_capacity};
};

void seed_log(EditorModel& model) {
    model.log->write(core::LogSeverity::info, "Strata Studio started");
}

sf::Color to_sf(sim::Color8 color) {
    return sf::Color(color.r, color.g, color.b, color.a);
}

ThrottleKind to_kind(ThrottleSource source) {
    switch (source) {
    case ThrottleSource::vsync:
        return ThrottleKind::vsync;
    case ThrottleSource::limiter:
        return ThrottleKind::limiter;
    case ThrottleSource::none:
        break;
    }
    return ThrottleKind::none;
}

void drain_events(sf::RenderWindow& window) {
    while (const std::optional<sf::Event> event = window.pollEvent()) {
        if (event->is<sf::Event::Closed>()) {
            window.close();
        }
    }
}

std::vector<double> probe_present_times(sf::RenderWindow& window) {
    core::Stopwatch settle;
    while (settle.elapsed_ms() < probe_settle_ms && window.isOpen()) {
        drain_events(window);
        window.clear(sf::Color(15, 17, 22, 255));
        window.display();
    }
    std::vector<double> measured;
    core::Stopwatch clock;
    for (int frame = 0; frame < probe_measured_frames && window.isOpen(); ++frame) {
        drain_events(window);
        window.clear(sf::Color(15, 17, 22, 255));
        clock.restart();
        window.display();
        measured.push_back(clock.elapsed_ms());
    }
    return measured;
}

void apply_pacing(sf::RenderWindow& window, ThrottleSource source) {
    window.setVerticalSyncEnabled(source == ThrottleSource::vsync);
}

}

std::expected<StudioReport, std::string> run_studio(const StudioOptions& options) {
    if (options.catalog == nullptr) {
        return std::unexpected("no scene catalog was provided");
    }
    const sim::SceneCatalog& catalog = *options.catalog;
    const std::optional<std::size_t> found_scene = catalog.index_of(options.scene);
    if (!found_scene) {
        return std::unexpected("unknown scene '" + options.scene + "'");
    }
    const std::size_t scene_index = *found_scene;
    if (options.force_default_layout) {
        std::error_code ignored;
        std::filesystem::remove(layout_file, ignored);
    }

    sf::RenderWindow window(sf::VideoMode(sf::Vector2u(options.width, options.height)), "Strata Studio");
    window.setVerticalSyncEnabled(options.vsync);
    const DisplayState display = read_display_state();
    std::vector<double> probe;
    if (options.vsync) {
        probe = probe_present_times(window);
    }
    PacingDecision pacing = decide_pacing(options.vsync, probe);
    apply_pacing(window, pacing.source);
    if (!ImGui::SFML::Init(window, false)) {
        return std::unexpected("cannot initialise the ImGui platform backend");
    }
    if (!configure_imgui(layout_file, options.look)) {
        destroy_plot_context();
        ImGui::SFML::Shutdown(window);
        return std::unexpected("cannot load the bundled editor font from " + font_path());
    }

    core::LogBuffer log;
    EditorModel model(log, catalog);
    model.hooks = options.hooks;
    model.workload_factory = options.workload_factory;
    model.seed = options.seed;
    model.seed_field = options.seed;
    model.threads = options.threads;
    seed_log(model);
    model.log->write(pacing.source == ThrottleSource::limiter ? core::LogSeverity::warn : core::LogSeverity::info,
                     std::format("frame pacing: {} ({}; {})", throttle_name(pacing.source), pacing.reason,
                                 describe_display(display)));
    if (options.entities > 0) {
        start_scene(model, scene_index, options.seed, options.entities,
                    sim::default_parameter_values(catalog[scene_index]));
    } else {
        select_scene(model, scene_index);
    }
    if (options.shadow_threads > 0) {
        enable_monitor(model, options.shadow_threads);
    }
    Editor editor(model, options.force_default_layout);
    editor.set_interpolation(true);

    StudioReport report;
    FrameWindows windows;
    core::Stopwatch frame_clock;
    core::Stopwatch stage_clock;
    std::uint64_t frames = 0;
    VsyncSupervisor supervisor(pacing.vsync_interval_ms);
    FrameLimiter limiter(limiter_frames_per_second);
    bool throttle_lost = false;
    bool loss_logged = false;
    while (window.isOpen() && !model.quit_requested &&
           !(options.exit_after_frames && frames >= *options.exit_after_frames)) {
        while (const std::optional<sf::Event> event = window.pollEvent()) {
            ImGui::SFML::ProcessEvent(window, *event);
            if (event->is<sf::Event::Closed>()) {
                window.close();
            }
        }
        if (!window.isOpen()) {
            break;
        }
        const double delta_ms = frame_clock.lap_ms();
        const double delta_seconds = std::max(delta_ms / 1000.0, minimum_delta_seconds);
        if (frames > 0) {
            model.frame_ms.push(delta_ms);
        }
        stage_clock.restart();
        advance_real_time(model, delta_seconds, &editor);
        const double sim_ms = stage_clock.lap_ms();
        editor.render_viewport_texture();
        stage_clock.restart();
        ImGui::SFML::Update(window, sf::seconds(static_cast<float>(delta_seconds)));
        editor.draw();
        window.clear(to_sf(sim::Color8{15, 17, 22, 255}));
        ImGui::SFML::Render(window);
        const double ui_ms = stage_clock.lap_ms();
        window.display();
        if (pacing.source == ThrottleSource::limiter) {
            limiter.wait();
        }
        const double present_ms = stage_clock.lap_ms();
        const PacingEvent pacing_event = frames > 0 ? supervisor.observe(pacing.source, delta_ms) : PacingEvent::none;
        if (pacing_event == PacingEvent::lost) {
            pacing.source = ThrottleSource::limiter;
            throttle_lost = true;
            pacing.reason = std::format("{} frames in a row were shorter than half of the {:.2f} ms vsync interval, "
                                        "so the display stopped pacing the window and the {} frames per second "
                                        "limiter took over",
                                        vsync_loss_frames, pacing.vsync_interval_ms, limiter_frames_per_second);
            apply_pacing(window, pacing.source);
            if (!loss_logged) {
                model.log->write(core::LogSeverity::warn, std::format("frame pacing: {}", pacing.reason));
                loss_logged = true;
            }
        } else if (pacing_event == PacingEvent::retried) {
            pacing.source = ThrottleSource::vsync;
            apply_pacing(window, pacing.source);
        } else if (pacing_event == PacingEvent::recovered) {
            pacing.reason = std::format("the display stopped pacing the window for a while and paces it again, "
                                        "so the {} frames per second limiter handed back to vertical sync",
                                        limiter_frames_per_second);
            model.log->write(core::LogSeverity::info, std::format("frame pacing: {}", pacing.reason));
            loss_logged = false;
        }
        if (frames >= warmup_frames) {
            const ViewportTiming& viewport = editor.viewport_timing();
            windows.frame.push(delta_ms);
            windows.sim.push(sim_ms);
            windows.extract.push(viewport.extract_ms);
            windows.build.push(viewport.build_ms);
            windows.submit.push(viewport.submit_ms);
            windows.ui.push(ui_ms);
            windows.present.push(present_ms);
        }
        ++frames;
    }

    ImGui::SaveIniSettingsToDisk(layout_file);
    report.layout_restored = editor.layout_restored();
    report.layout_outdated = editor.layout_outdated();
    report.throttle = to_kind(pacing.source);
    report.throttle_lost_during_run = throttle_lost;
    report.vsync_interval_ms = pacing.vsync_interval_ms;
    report.throttle_reason = pacing.reason;
    report.display_description = describe_display(display);
    report.frames = frames;
    report.frame_ms = windows.frame.summary();
    report.warmup_frames = std::min(frames, warmup_frames);
    report.ticks = viewed_state(model).tick;
    report.threads = model.threads;
    report.entities = sim::scene_entity_count(viewed_state(model)).value_or(0);
    if (model.network.active()) {
        const NetworkReadout readout = model.network.readout();
        report.session.active = true;
        report.session.frames = readout.frame;
        report.session.rollbacks = readout.rollbacks;
        report.session.resimulated_ticks = readout.resimulated_ticks;
        report.session.max_resimulated = readout.max_resimulated;
        report.session.stalls = readout.stalls;
        report.session.mean_resimulated = readout.mean_resimulated;
        report.session.desync = readout.desync.has_value();
        report.session.hash_first = readout.peers[0].current_hash;
        report.session.hash_second = readout.peers[1].current_hash;
    }
    report.vsync = options.vsync;
    report.tick_ms = model.tick_ms.summary();
    report.sim_ms = windows.sim.summary();
    report.extract_ms = windows.extract.summary();
    report.build_ms = windows.build.summary();
    report.submit_ms = windows.submit.summary();
    report.ui_ms = windows.ui.summary();
    report.present_ms = windows.present.summary();
    destroy_plot_context();
    ImGui::SFML::Shutdown(window);
    return report;
}

}
