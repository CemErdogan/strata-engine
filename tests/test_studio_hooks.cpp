#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "editor_model.h"
#include "png_compare.h"
#include "scene_catalog_fixture.h"
#include "strata/core/log_buffer.h"
#include "strata/samples_ui/hud_style.h"
#include "strata/studio/capture_ui.h"
#include "strata/studio/scene_hooks.h"

namespace {

using strata::studio::HudContext;
using strata::studio::SceneHooks;
using strata::studio::ViewportInput;

constexpr int per_channel_tolerance = 6;
constexpr double allowed_differing_fraction = 0.002;

void draw_test_hud(const HudContext& context) {
    using strata::samples_ui::HudCardSpec;
    using strata::samples_ui::HudCorner;
    struct CardPlan {
        const char* id;
        HudCorner corner;
        float stack;
    };
    constexpr CardPlan plans[] = {
        {"hud_top_left", HudCorner::top_left, 0.0F},
        {"hud_top_right", HudCorner::top_right, 0.0F},
        {"hud_bottom_left", HudCorner::bottom_left, 0.0F},
        {"hud_bottom_right", HudCorner::bottom_right, 0.0F},
        {"hud_top_left_second", HudCorner::top_left, 124.0F},
    };
    for (const CardPlan& plan : plans) {
        if (strata::samples_ui::begin_hud_card(context, plan.id, HudCardSpec{plan.corner, 180.0F, plan.stack})) {
            strata::samples_ui::hud_title(plan.id);
            strata::samples_ui::hud_value_row("tick", "1");
            strata::samples_ui::hud_meter("charge", 0.6F, "60 %");
        }
        strata::samples_ui::end_hud_card();
    }
    const HudCardSpec quiet{HudCorner::top_center, 0.0F, 0.0F, 0.0F, true};
    if (strata::samples_ui::begin_hud_card(context, "hud_quiet", quiet)) {
        strata::samples_ui::hud_headline("Headline");
        strata::samples_ui::hud_caption("caption in the small font");
        strata::samples_ui::hud_spacer(4.0F);
        strata::samples_ui::hud_legend_row(strata::samples_ui::hud_color(92, 220, 212), strata::studio::HudGlyph::dart,
                                           "dart", "1,360");
        strata::samples_ui::hud_legend_row(strata::samples_ui::hud_color(150, 218, 126),
                                           strata::studio::HudGlyph::diamond, "diamond", "1,280");
        strata::samples_ui::hud_legend_row(strata::samples_ui::hud_color(172, 160, 246),
                                           strata::studio::HudGlyph::ellipse, "ellipse", "1,280");
        strata::samples_ui::hud_legend_row(strata::samples_ui::hud_color(255, 104, 66), strata::studio::HudGlyph::chevron,
                                           "chevron", "80");
        strata::samples_ui::hud_chip("filled", strata::samples_ui::hud_color(107, 230, 158), {true, false});
        strata::samples_ui::hud_chip("outline", strata::samples_ui::hud_color(255, 200, 102), {false, true});
        strata::samples_ui::hud_right_chip("right", strata::samples_ui::hud_color(255, 102, 107), {true, false});
        strata::samples_ui::hud_small_row("small row", "42");
        strata::studio::hud_right_text(strata::samples_ui::hud_paint().muted, "right aligned text");
    }
    strata::samples_ui::end_hud_card();
    static constexpr strata::studio::HookBinding hints[] = {{"Key", "action"}, {"Ctrl+K", "another action"}};
    strata::samples_ui::hud_hint_bar(context, hints);
}

void map_test_input(const ViewportInput& input, const strata::sim::SceneState& state,
                    std::vector<strata::sim::ComponentEdit>& edits) {
    if (!input.pressed(strata::studio::HookButton::primary) || !state.simulation) {
        return;
    }
    for (const strata::ecs::ComponentReflection& reflection : state.simulation->reflection().all()) {
        if (reflection.name == "Position") {
            edits.push_back(strata::sim::ComponentEdit{strata::ecs::Entity{7, 0}, reflection.component, 0,
                                                       strata::ecs::FieldType::f32,
                                                       std::bit_cast<std::uint32_t>(input.world_x)});
        }
    }
}

const SceneHooks blank_hud_hooks{"blank", &draw_test_hud, nullptr, nullptr, false};
const SceneHooks swarm_input_hooks{"swarm", nullptr, &map_test_input, nullptr, true};

std::filesystem::path scratch(const std::string& name) {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_" + name + "_" + std::to_string(::getpid()));
    std::filesystem::create_directories(directory);
    return directory;
}

bool capture(std::span<const SceneHooks> hooks, const std::filesystem::path& out) {
    strata::studio::CaptureOptions options;
    options.catalog = &strata::tests::builtin_catalog();
    options.hooks = hooks;
    options.panel = "viewport";
    options.scene = "blank";
    options.tick = 1;
    options.seed = 1;
    options.out = out.string();
    return strata::studio::capture_ui(options).has_value();
}

struct ModelRun {
    std::uint64_t hash = 0;
    std::size_t pending_after_step = 0;
    std::size_t pending_before_step = 0;
};

ModelRun run_swarm_with_click(bool click, bool playback, const SceneHooks* hooks) {
    strata::core::LogBuffer log;
    strata::studio::EditorModel model(log, strata::tests::builtin_catalog());
    model.measure_ticks = false;
    model.playing = false;
    model.threads = 1;
    if (hooks != nullptr) {
        model.hooks = std::span<const SceneHooks>(hooks, 1);
    }
    const std::size_t index = strata::tests::builtin_catalog().index_of("swarm").value();
    strata::studio::start_scene(
        model, index, 1, 300, strata::sim::default_parameter_values(strata::tests::builtin_catalog()[index]));
    for (int tick = 0; tick < 3; ++tick) {
        strata::studio::step_tick(model);
    }
    model.replay.playback = playback;
    ViewportInput input;
    input.hovered = true;
    input.world_x = 321.0F;
    input.button_pressed[static_cast<std::size_t>(strata::studio::HookButton::primary)] = click;
    strata::studio::apply_scene_hook_input(model, &input);
    ModelRun run;
    run.pending_before_step = model.state.pending_input.edits.size();
    model.replay.playback = false;
    strata::studio::step_tick(model);
    run.pending_after_step = model.state.pending_input.edits.size();
    run.hash = strata::sim::scene_state_hash(model.state).value();
    return run;
}

}

TEST_CASE("a scene hook's input mapping reaches the world only through the queued edit path") {
    const ModelRun idle = run_swarm_with_click(false, false, &swarm_input_hooks);
    const ModelRun clicked = run_swarm_with_click(true, false, &swarm_input_hooks);
    const ModelRun repeated = run_swarm_with_click(true, false, &swarm_input_hooks);
    const ModelRun without_hooks = run_swarm_with_click(true, false, nullptr);
    CHECK(idle.pending_before_step == 0);
    CHECK(clicked.pending_before_step == 1);
    CHECK(clicked.pending_after_step == 0);
    CHECK(clicked.hash != idle.hash);
    CHECK(clicked.hash == repeated.hash);
    CHECK(without_hooks.pending_before_step == 0);
    CHECK(without_hooks.hash == idle.hash);
}

TEST_CASE("a scene hook cannot queue edits while a recording is being replayed") {
    const ModelRun replaying = run_swarm_with_click(true, true, &swarm_input_hooks);
    CHECK(replaying.pending_before_step == 0);
}

TEST_CASE("the shared HUD style draws cards in every viewport corner without touching the world") {
    const std::filesystem::path directory = scratch("hud");
    const std::filesystem::path plain = directory / "plain.png";
    const std::filesystem::path with_hud = directory / "hud.png";
    REQUIRE(capture({}, plain));
    REQUIRE(capture(std::span<const SceneHooks>(&blank_hud_hooks, 1), with_hud));
    const strata::tests::ImageDifference difference =
        strata::tests::compare_png_files(with_hud, plain, per_channel_tolerance);
    REQUIRE(difference.comparable);
    CHECK(difference.differing_pixels > 4000);
    const std::filesystem::path reference = std::filesystem::path(STRATA_REFERENCE_DIR) / "hud-cards.png";
    const char* update = std::getenv("STRATA_UPDATE_REFERENCES");
    if (update != nullptr && std::string(update) == "1") {
        std::filesystem::copy_file(with_hud, reference, std::filesystem::copy_options::overwrite_existing);
    }
    REQUIRE(std::filesystem::exists(reference));
    const strata::tests::ImageDifference against_reference =
        strata::tests::compare_png_files(with_hud, reference, per_channel_tolerance);
    REQUIRE(against_reference.comparable);
    CHECK(against_reference.differing_fraction() <= allowed_differing_fraction);
}
