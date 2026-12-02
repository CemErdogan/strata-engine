#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "asset_paths.h"
#include "editor_model.h"
#include "frame_pacing.h"
#include "layout_spec.h"
#include "shortcuts.h"
#include "strata/core/log_buffer.h"
#include "strata/core/stopwatch.h"
#include "strata/render/camera.h"
#include "scene_catalog_fixture.h"
#include "viewport_pick.h"

namespace {

using strata::ecs::Entity;
using strata::render::Camera;
using strata::render::Point2;
using strata::studio::ShortcutAction;

constexpr std::array<ShortcutAction, 15> all_actions = {
    ShortcutAction::play_pause,       ShortcutAction::pause,          ShortcutAction::step,
    ShortcutAction::restart,          ShortcutAction::focus_seed,     ShortcutAction::cycle_threads,
    ShortcutAction::previous_scene,   ShortcutAction::next_scene,     ShortcutAction::slower,
    ShortcutAction::faster,           ShortcutAction::play_mode,      ShortcutAction::leave_play_mode,
    ShortcutAction::restore_default_layout, ShortcutAction::show_shortcuts, ShortcutAction::quit};

struct ModelFixture {
    strata::core::LogBuffer log;
    strata::studio::EditorModel model{log, strata::tests::builtin_catalog()};

    ModelFixture() {
        model.measure_ticks = false;
        model.threads = 1;
        strata::studio::select_scene(model, 0);
    }
};

}

TEST_CASE("every shortcut action has exactly one binding and no two bindings share a key") {
    const auto bindings = strata::studio::shortcut_bindings();
    CHECK(bindings.size() == all_actions.size());
    for (const ShortcutAction action : all_actions) {
        const auto* binding = strata::studio::find_binding(action);
        REQUIRE(binding != nullptr);
        CHECK_FALSE(binding->key_label.empty());
        CHECK_FALSE(binding->name.empty());
        CHECK_FALSE(binding->where.empty());
    }
    std::set<std::tuple<int, bool, bool>> seen;
    for (const auto& binding : bindings) {
        const bool inserted = seen.insert({static_cast<int>(binding.key), binding.command, binding.shift}).second;
        CHECK(inserted);
        const auto found = strata::studio::find_action(binding.key, binding.command, binding.shift);
        REQUIRE(found.has_value());
        CHECK(*found == binding.action);
    }
}

TEST_CASE("every toolbar control has a shortcut for each of its actions") {
    const auto controls = strata::studio::toolbar_controls();
    std::set<std::string> labels;
    for (const auto& control : controls) {
        labels.insert(std::string(control.label));
        REQUIRE_FALSE(control.actions.empty());
        for (const ShortcutAction action : control.actions) {
            CHECK(strata::studio::find_binding(action) != nullptr);
        }
    }
    for (const char* expected : {"Scene", "Play", "Pause", "Step", "Restart", "Seed", "Threads", "Speed", "Play mode"}) {
        CHECK(labels.contains(expected));
    }
}

TEST_CASE("shortcut actions drive the model the way the toolbar does") {
    ModelFixture fixture;
    strata::studio::EditorModel& model = fixture.model;
    model.playing = true;
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::play_pause));
    CHECK_FALSE(model.playing);
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::play_pause));
    CHECK(model.playing);
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::pause));
    CHECK_FALSE(model.playing);
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::step));
    CHECK(model.state.tick == 1);
    CHECK_FALSE(model.playing);
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::restart));
    CHECK(model.state.tick == 0);

    const std::size_t scene_count = strata::tests::builtin_catalog().scenes().size();
    const std::size_t first = model.scene_index;
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::next_scene));
    CHECK(model.scene_index == (first + 1) % scene_count);
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::previous_scene));
    CHECK(model.scene_index == first);
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::previous_scene));
    CHECK(model.scene_index == (first + scene_count - 1) % scene_count);

    model.time_scale_index = strata::studio::default_time_scale_index;
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::faster));
    CHECK(model.time_scale_index == strata::studio::default_time_scale_index + 1);
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::slower));
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::slower));
    CHECK(model.time_scale_index == strata::studio::default_time_scale_index - 1);
    model.time_scale_index = 0;
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::slower));
    CHECK(model.time_scale_index == 0);

    const std::uint32_t threads_before = model.threads;
    CHECK(strata::studio::apply_model_action(model, ShortcutAction::cycle_threads));
    CHECK(model.threads != threads_before);

    CHECK(strata::studio::apply_model_action(model, ShortcutAction::quit));
    CHECK(model.quit_requested);

    for (const ShortcutAction ui_action : {ShortcutAction::focus_seed, ShortcutAction::play_mode,
                                           ShortcutAction::leave_play_mode, ShortcutAction::restore_default_layout,
                                           ShortcutAction::show_shortcuts}) {
        CHECK_FALSE(strata::studio::apply_model_action(model, ui_action));
    }
}

TEST_CASE("picking finds the entity under the cursor after a pan and after a zoom") {
    strata::sim::DrawList list;
    list.items.push_back({100.0F, 100.0F, 3.0F, {}, strata::sim::ShapeKind::circle, Entity{5, 0}});
    list.items.push_back({140.0F, 100.0F, 3.0F, {}, strata::sim::ShapeKind::circle, Entity{2, 0}});
    list.items.push_back({400.0F, 300.0F, 8.0F, {}, strata::sim::ShapeKind::rectangle, Entity{9, 0}});

    strata::studio::ViewportMapping mapping;
    mapping.origin_x = 360.0F;
    mapping.origin_y = 96.0F;
    mapping.width = 740.0F;
    mapping.height = 590.0F;
    mapping.target_width = 740;
    mapping.target_height = 590;

    Camera camera = strata::render::fit_camera(1280.0F, 720.0F, mapping.target_width, mapping.target_height, 0.08F);
    const auto screen_of = [&](const Camera& view, Point2 world) {
        const Point2 pixel = strata::render::world_to_pixel(view, world, mapping.target_width, mapping.target_height);
        return strata::studio::target_pixel_to_screen(mapping, pixel);
    };
    const auto pick = [&](const Camera& view, Point2 world) {
        const Point2 screen = screen_of(view, world);
        return strata::studio::pick_at_screen(list, view, mapping, screen.x, screen.y);
    };

    REQUIRE(pick(camera, Point2{100.0F, 100.0F}).has_value());
    CHECK(pick(camera, Point2{100.0F, 100.0F})->index == 5);
    CHECK(pick(camera, Point2{400.0F, 300.0F})->index == 9);

    const Point2 before = screen_of(camera, Point2{100.0F, 100.0F});
    strata::studio::pan_camera_by_screen_delta(camera, mapping, 120.0F, -45.0F);
    const Point2 after = screen_of(camera, Point2{100.0F, 100.0F});
    CHECK(after.x == Catch::Approx(before.x + 120.0F).margin(0.01));
    CHECK(after.y == Catch::Approx(before.y - 45.0F).margin(0.01));
    REQUIRE(pick(camera, Point2{100.0F, 100.0F}).has_value());
    CHECK(pick(camera, Point2{100.0F, 100.0F})->index == 5);
    CHECK_FALSE(strata::studio::pick_at_screen(list, camera, mapping, before.x, before.y).has_value());

    const Point2 cursor = screen_of(camera, Point2{140.0F, 100.0F});
    strata::studio::zoom_camera_at_screen(camera, mapping, cursor.x, cursor.y, 6.0F);
    const Point2 anchored = screen_of(camera, Point2{140.0F, 100.0F});
    CHECK(anchored.x == Catch::Approx(cursor.x).margin(0.05));
    CHECK(anchored.y == Catch::Approx(cursor.y).margin(0.05));
    const auto zoomed_second = strata::studio::pick_at_screen(list, camera, mapping, cursor.x, cursor.y);
    REQUIRE(zoomed_second.has_value());
    CHECK(zoomed_second->index == 2);
    const Point2 zoomed_first = screen_of(camera, Point2{100.0F, 100.0F});
    const auto first_hit = strata::studio::pick_at_screen(list, camera, mapping, zoomed_first.x, zoomed_first.y);
    if (zoomed_first.x >= mapping.origin_x && zoomed_first.x < mapping.origin_x + mapping.width) {
        REQUIRE(first_hit.has_value());
        CHECK(first_hit->index == 5);
    }
    CHECK_FALSE(strata::studio::pick_at_screen(list, camera, mapping, cursor.x, cursor.y + 60.0F).has_value());
}

TEST_CASE("picking follows a viewport whose texture is scaled on screen") {
    strata::sim::DrawList list;
    list.items.push_back({50.0F, 80.0F, 3.0F, {}, strata::sim::ShapeKind::circle, Entity{3, 0}});
    strata::studio::ViewportMapping mapping;
    mapping.origin_x = 100.0F;
    mapping.origin_y = 50.0F;
    mapping.width = 800.0F;
    mapping.height = 400.0F;
    mapping.target_width = 400;
    mapping.target_height = 200;
    const Camera camera{50.0F, 100.0F, 2.0F};
    const Point2 pixel = strata::render::world_to_pixel(camera, Point2{50.0F, 80.0F}, 400, 200);
    const Point2 screen = strata::studio::target_pixel_to_screen(mapping, pixel);
    CHECK(screen.x == Catch::Approx(100.0F + pixel.x * 2.0F));
    const auto hit = strata::studio::pick_at_screen(list, camera, mapping, screen.x, screen.y);
    REQUIRE(hit.has_value());
    CHECK(hit->index == 3);
}

TEST_CASE("frame pacing picks the throttle source from an empty-frame probe") {
    using strata::studio::ThrottleSource;
    const std::vector<double> paced = {8.3, 8.4, 8.3, 8.2, 8.5, 8.3};
    const std::vector<double> idle = {0.2, 0.3, 0.2, 0.25, 0.3, 0.2};
    const auto off = strata::studio::decide_pacing(false, paced);
    CHECK(off.source == ThrottleSource::none);
    const auto vsync = strata::studio::decide_pacing(true, paced);
    CHECK(vsync.source == ThrottleSource::vsync);
    CHECK(vsync.vsync_interval_ms == Catch::Approx(8.3).margin(0.1));
    const auto limiter = strata::studio::decide_pacing(true, idle);
    CHECK(limiter.source == ThrottleSource::limiter);
    CHECK_FALSE(limiter.reason.empty());
    const std::vector<double> mostly_idle = {0.2, 0.3, 0.2, 8.3, 0.2, 0.3};
    CHECK(strata::studio::decide_pacing(true, mostly_idle).source == ThrottleSource::limiter);
    CHECK(strata::studio::median_of(std::vector<double>{3.0, 1.0, 2.0}) == 2.0);
    CHECK(strata::studio::median_of(std::vector<double>{4.0, 1.0}) == 2.5);
    CHECK(strata::studio::median_of({}) == 0.0);
}

TEST_CASE("the vsync watchdog trips only after a sustained run of frames far below the vsync interval") {
    strata::studio::VsyncWatchdog watchdog(8.3);
    for (int frame = 0; frame < strata::studio::vsync_loss_frames - 1; ++frame) {
        CHECK_FALSE(watchdog.observe(1.0));
    }
    CHECK_FALSE(watchdog.observe(8.4));
    for (int frame = 0; frame < strata::studio::vsync_loss_frames - 1; ++frame) {
        CHECK_FALSE(watchdog.observe(3.0));
    }
    CHECK(watchdog.observe(3.0));
    strata::studio::VsyncWatchdog steady(8.3);
    for (int frame = 0; frame < 200; ++frame) {
        CHECK_FALSE(steady.observe(8.3 + 0.1 * static_cast<double>(frame % 3)));
    }
}

TEST_CASE("the vsync supervisor falls back to the limiter and hands back once the display paces again") {
    using strata::studio::PacingEvent;
    using strata::studio::ThrottleSource;
    strata::studio::VsyncSupervisor supervisor(8.3);
    for (int frame = 0; frame < 100; ++frame) {
        CHECK(supervisor.observe(ThrottleSource::limiter, 16.6) == PacingEvent::none);
    }
    for (int frame = 0; frame < strata::studio::vsync_loss_frames - 1; ++frame) {
        CHECK(supervisor.observe(ThrottleSource::vsync, 1.0) == PacingEvent::none);
    }
    CHECK(supervisor.observe(ThrottleSource::vsync, 1.0) == PacingEvent::lost);
    double waited_ms = 0.0;
    PacingEvent event = PacingEvent::none;
    while (event == PacingEvent::none) {
        event = supervisor.observe(ThrottleSource::limiter, 16.6);
        waited_ms += 16.6;
    }
    CHECK(event == PacingEvent::retried);
    CHECK(waited_ms >= strata::studio::vsync_retry_ms);
    CHECK(waited_ms < strata::studio::vsync_retry_ms + 17.0);
    for (int frame = 0; frame < strata::studio::vsync_loss_frames - 1; ++frame) {
        CHECK(supervisor.observe(ThrottleSource::vsync, 1.0) == PacingEvent::none);
    }
    CHECK(supervisor.observe(ThrottleSource::vsync, 1.0) == PacingEvent::lost);
    event = PacingEvent::none;
    while (event == PacingEvent::none) {
        event = supervisor.observe(ThrottleSource::limiter, 16.6);
    }
    CHECK(event == PacingEvent::retried);
    for (int frame = 0; frame < strata::studio::vsync_recovery_frames - 1; ++frame) {
        CHECK(supervisor.observe(ThrottleSource::vsync, 8.3) == PacingEvent::none);
    }
    CHECK(supervisor.observe(ThrottleSource::vsync, 8.3) == PacingEvent::recovered);
    for (int frame = 0; frame < 200; ++frame) {
        CHECK(supervisor.observe(ThrottleSource::vsync, 8.3) == PacingEvent::none);
    }
}

TEST_CASE("the frame limiter holds the requested frame rate") {
    strata::studio::FrameLimiter limiter(100);
    strata::core::Stopwatch watch;
    constexpr int frames = 20;
    for (int frame = 0; frame < frames; ++frame) {
        limiter.wait();
    }
    const double elapsed = watch.elapsed_ms();
    CHECK(elapsed >= 0.98 * 10.0 * frames);
}

TEST_CASE("assets are found next to the executable first and at the compile-time path second") {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("strata_assets_" + std::to_string(::getpid()));
    fs::remove_all(root);
    for (const char* directory : {"same/assets/fonts", "parent/assets/fonts", "parent/bin", "compiled/fonts", "none/bin"}) {
        fs::create_directories(root / directory);
    }
    for (const char* file : {"same/assets/fonts/f.ttf", "parent/assets/fonts/f.ttf", "compiled/fonts/f.ttf"}) {
        std::ofstream(root / file) << "x";
    }
    const std::string fallback = (root / "compiled").string();
    CHECK(strata::studio::resolve_asset_path(root / "same", "fonts/f.ttf", fallback) ==
          (root / "same" / "assets" / "fonts" / "f.ttf").string());
    CHECK(strata::studio::resolve_asset_path(root / "parent" / "bin", "fonts/f.ttf", fallback) ==
          (root / "parent" / "assets" / "fonts" / "f.ttf").string());
    CHECK(strata::studio::resolve_asset_path(root / "none" / "bin", "fonts/f.ttf", fallback) ==
          (root / "compiled" / "fonts" / "f.ttf").string());
    CHECK(strata::studio::resolve_asset_path({}, "fonts/f.ttf", fallback) ==
          (root / "compiled" / "fonts" / "f.ttf").string());
    fs::remove_all(root);
}

TEST_CASE("the bundled font resolves to an existing file") {
    CHECK(std::filesystem::is_regular_file(strata::studio::font_path()));
}

TEST_CASE("the layout signature is stable and every panel has a dock area") {
    CHECK(strata::studio::layout_signature() == strata::studio::layout_signature());
    CHECK(strata::studio::layout_signature() != 0);
    std::set<std::string> titles;
    for (const auto& entry : strata::studio::default_dock_entries) {
        CHECK(titles.insert(std::string(entry.title)).second);
    }
    CHECK(titles.size() == 14);
    strata::studio::LayoutRecord record;
    CHECK_FALSE(strata::studio::layout_is_current(record));
    record.found = true;
    record.signature = strata::studio::layout_signature() ^ 1ULL;
    CHECK_FALSE(strata::studio::layout_is_current(record));
    record.signature = strata::studio::layout_signature();
    CHECK(strata::studio::layout_is_current(record));
}
