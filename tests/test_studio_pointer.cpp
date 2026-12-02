#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "editor_model.h"
#include "headless_editor.h"
#include "sample_catalog_fixture.h"
#include "strata/core/log_buffer.h"
#include "strata/render/camera.h"
#include "strata/samples/last_block.h"
#include "strata/samples_ui/last_block_hooks.h"
#include "strata/sim/scene_run.h"

namespace {

namespace block = strata::samples::block;
using block::CellKind;
using strata::samples_ui::BlockTool;

constexpr unsigned window_width = 1280;
constexpr unsigned window_height = 800;

struct Cell {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

struct Point {
    float x = 0.0F;
    float y = 0.0F;
};

struct Desk {
    explicit Desk(bool autoplay)
        : model(log, strata::tests::full_catalog()), hooks{strata::samples_ui::last_block_hooks()} {
        model.measure_ticks = false;
        model.synthetic_timing = true;
        model.playing = false;
        model.hooks = std::span<const strata::studio::SceneHooks>(&hooks, 1);
        const std::size_t index = strata::tests::full_catalog().index_of(block::scene_name).value();
        strata::studio::start_scene(model, index, 3, 0, {64.0, 4.0, 10.0, 4.0, 24.0, 12.0, autoplay ? 1.0 : 0.0});
        strata::sim::ensure_simulation(strata::studio::current_scene(model), model.state);
        editor = std::make_unique<strata::studio::HeadlessEditor>(model, window_width, window_height);
        REQUIRE(editor->ready());
        editor->set_play_mode(true);
        editor->move_pointer(-100.0F, -100.0F);
        editor->frames(8);
    }

    const block::CityMap& city() const { return *block::city_of(*model.state.simulation); }
    block::Summary summary() const { return block::summarize(*model.state.simulation); }

    Point screen_of(Cell cell) const {
        const strata::render::Point2 pixel = strata::render::world_to_pixel(
            editor->camera(),
            strata::render::Point2{(static_cast<float>(cell.x) + 0.5F) * block::cell_size,
                                   (static_cast<float>(cell.y) + 0.5F) * block::cell_size},
            window_width, window_height);
        return Point{pixel.x, pixel.y};
    }

    void tick() { strata::studio::step_tick(model); }

    void click(Point point) {
        editor->move_pointer(point.x, point.y);
        editor->frames(2);
        editor->set_primary_button(true);
        editor->frames(2);
        editor->set_primary_button(false);
        editor->frame();
        tick();
        editor->frame();
    }

    void drag(Point from, Point to) {
        constexpr int steps = 10;
        editor->move_pointer(from.x, from.y);
        editor->frames(2);
        editor->set_primary_button(true);
        editor->frames(2);
        for (int step = 1; step <= steps; ++step) {
            const float along = static_cast<float>(step) / static_cast<float>(steps);
            editor->move_pointer(from.x + (to.x - from.x) * along, from.y + (to.y - from.y) * along);
            editor->frame();
        }
        editor->set_primary_button(false);
        editor->frame();
        tick();
        editor->frame();
    }

    void use(BlockTool tool) { model.hud_flags = strata::samples_ui::with_block_tool(model.hud_flags, tool); }

    bool shows(std::string_view id) {
        editor->frames(3);
        return editor->hud_output().find(id) != nullptr;
    }

    void press(std::string_view id) {
        editor->frames(3);
        const strata::studio::HudRegion* region = editor->hud_output().find(id);
        REQUIRE(region != nullptr);
        REQUIRE(region->enabled);
        click(Point{region->rect.x + region->rect.width * 0.5F, region->rect.y + region->rect.height * 0.5F});
    }

    BlockTool tool() const { return strata::samples_ui::block_tool_of(model.hud_flags); }
    std::uint32_t orders() const { return summary().commands_accepted + summary().commands_rejected; }

    strata::core::LogBuffer log;
    strata::studio::EditorModel model;
    strata::studio::SceneHooks hooks;
    std::unique_ptr<strata::studio::HeadlessEditor> editor;
};

std::vector<Cell> cells_of_kind(const block::CityMap& city, CellKind kind) {
    std::vector<Cell> cells;
    for (std::uint32_t y = 0; y < city.rows; ++y) {
        for (std::uint32_t x = 0; x < city.columns; ++x) {
            if (city.at(x, y) == kind) {
                cells.push_back(Cell{x, y});
            }
        }
    }
    return cells;
}

Cell first_wall_site(const Desk& desk) {
    const block::CityMap& city = desk.city();
    for (std::uint32_t y = 2; y + 2 < city.rows; ++y) {
        for (std::uint32_t x = 2; x + 2 < city.columns; ++x) {
            const block::OrderPreview preview = block::preview_order(
                *desk.model.state.simulation, block::PlayerCommand{block::CommandKind::place_wood_wall, x, y, 0, 0, 0});
            if (preview.result == block::CommandResult::accepted) {
                return Cell{x, y};
            }
        }
    }
    FAIL("no cell takes a wall");
    return Cell{};
}

}

TEST_CASE("a click in the window places with the picked tool and a drag on open ground pans the camera") {
    Desk desk(false);
    const Cell site = first_wall_site(desk);
    desk.click(desk.screen_of(site));
    CHECK(desk.summary().walls == 1);
    CHECK(desk.summary().last_result == block::CommandResult::accepted);
    const std::uint32_t orders = desk.summary().commands_accepted + desk.summary().commands_rejected;
    const strata::render::Camera before = desk.editor->camera();
    const std::vector<Cell> roofs = cells_of_kind(desk.city(), CellKind::building);
    const Point grab = desk.screen_of(roofs[roofs.size() / 2]);
    desk.drag(grab, Point{grab.x + 120.0F, grab.y - 60.0F});
    const strata::render::Camera after = desk.editor->camera();
    CHECK(std::abs((before.center_x - after.center_x) * after.scale - 120.0F) < 12.0F);
    CHECK(std::abs((before.center_y - after.center_y) * after.scale + 60.0F) < 12.0F);
    CHECK(after.scale == before.scale);
    CHECK(desk.summary().commands_accepted + desk.summary().commands_rejected == orders);
    CHECK(desk.summary().walls == 1);
}

TEST_CASE("a drag that starts on a unit moves the unit and leaves the camera where it was") {
    Desk desk(false);
    const std::vector<Cell> roofs = cells_of_kind(desk.city(), CellKind::building);
    const Cell from = roofs[roofs.size() / 3];
    const Cell to = roofs[roofs.size() / 2];
    desk.use(BlockTool::gunner);
    desk.click(desk.screen_of(from));
    REQUIRE(desk.summary().units == 1);
    const strata::render::Camera before = desk.editor->camera();
    desk.drag(desk.screen_of(from), desk.screen_of(to));
    const std::vector<block::UnitView> units = block::units_of(*desk.model.state.simulation);
    REQUIRE(units.size() == 1);
    CHECK(units[0].x == to.x);
    CHECK(units[0].y == to.y);
    const strata::render::Camera after = desk.editor->camera();
    CHECK(after.center_x == before.center_x);
    CHECK(after.center_y == before.center_y);
}

TEST_CASE("the bar picks what to place, starts the defence, pauses it for more placements and resumes") {
    using strata::samples_ui::BlockMenu;
    Desk desk(false);
    const strata::render::Camera camera = desk.editor->camera();
    const std::vector<Cell> roofs = cells_of_kind(desk.city(), CellKind::building);
    CHECK(desk.shows("walls"));
    CHECK(desk.shows("units"));
    CHECK(desk.shows("start"));
    CHECK(desk.shows("wood"));
    CHECK(desk.shows("brick"));
    CHECK(desk.shows("remove"));
    CHECK_FALSE(desk.shows("pause"));
    desk.press("brick");
    CHECK(desk.tool() == BlockTool::brick_wall);
    CHECK(desk.orders() == 0);
    CHECK(desk.summary().walls == 0);
    desk.click(desk.screen_of(first_wall_site(desk)));
    CHECK(desk.summary().walls_used_by_kind[block::brick_wall_kind] == 1);
    CHECK(desk.summary().walls_used_by_kind[block::wood_wall_kind] == 0);
    desk.press("units");
    CHECK(strata::samples_ui::block_menu_of(desk.model.hud_flags) == BlockMenu::units);
    CHECK(desk.tool() == BlockTool::none);
    CHECK_FALSE(desk.shows("wood"));
    desk.press("gunner");
    const Cell post = roofs[roofs.size() / 3];
    desk.click(desk.screen_of(post));
    CHECK(desk.summary().units_used_by_kind[block::gunner_kind] == 1);
    CHECK(desk.orders() == 2);
    desk.press("start");
    CHECK(desk.summary().phase == block::Phase::defence);
    CHECK_FALSE(desk.shows("walls"));
    CHECK_FALSE(desk.shows("start"));
    CHECK(desk.shows("pause"));
    CHECK(desk.shows("horde"));
    CHECK(desk.tool() == BlockTool::none);
    desk.press("pause");
    CHECK(desk.summary().phase == block::Phase::paused);
    CHECK(desk.shows("start"));
    desk.press("walls");
    CHECK(desk.shows("wood"));
    CHECK_FALSE(desk.shows("remove"));
    desk.press("wood");
    desk.click(desk.screen_of(first_wall_site(desk)));
    CHECK(desk.summary().walls_used_by_kind[block::wood_wall_kind] == 1);
    CHECK(desk.summary().walls == 2);
    desk.click(desk.screen_of(post));
    CHECK(desk.tool() == BlockTool::move_unit);
    const Cell next = roofs[roofs.size() / 2];
    desk.click(desk.screen_of(next));
    const std::vector<block::UnitView> units = block::units_of(*desk.model.state.simulation);
    REQUIRE(units.size() == 1);
    CHECK(units[0].x == next.x);
    CHECK(units[0].y == next.y);
    CHECK(units[0].redeploy == block::redeploy_ticks);
    CHECK(desk.tool() == BlockTool::none);
    desk.press("start");
    CHECK(desk.summary().phase == block::Phase::defence);
    CHECK(desk.summary().commands_rejected == 0);
    const strata::render::Camera after = desk.editor->camera();
    CHECK(after.center_x == camera.center_x);
    CHECK(after.center_y == camera.center_y);
    CHECK(after.scale == camera.scale);
}

TEST_CASE("the bar of the scripted run hands the game over and calls hordes") {
    Desk desk(true);
    CHECK(desk.shows("play_yourself"));
    CHECK_FALSE(desk.shows("walls"));
    while (desk.summary().phase == block::Phase::build) {
        desk.tick();
    }
    const std::uint64_t spawned = desk.summary().spawned;
    desk.press("horde");
    CHECK(desk.summary().last_result == block::CommandResult::accepted);
    for (int tick = 0; tick < 60; ++tick) {
        desk.tick();
    }
    CHECK(desk.summary().spawned > spawned);
    CHECK(desk.summary().autoplay);
    desk.press("play_yourself");
    CHECK_FALSE(desk.summary().autoplay);
    CHECK(desk.summary().phase == block::Phase::build);
    CHECK(desk.summary().walls == 0);
    CHECK(desk.shows("wood"));
    CHECK(desk.tool() == BlockTool::wood_wall);
}

TEST_CASE("the horde size buttons restart the scene with that many walkers held") {
    Desk desk(true);
    for (const std::string_view id : {"size_game", "size_200k", "size_300k", "size_400k", "size_500k", "size_1m"}) {
        CHECK(desk.shows(id));
    }
    desk.hooks.history_entity_limit = 1000;
    CHECK(desk.model.requested_entities == 0);
    CHECK(desk.model.history.enabled);
    desk.press("size_200k");
    CHECK(desk.model.requested_entities == 200000);
    CHECK(desk.model.state.entity_count == 200000);
    CHECK(desk.summary().walkers == 0);
    CHECK(desk.city().columns == 448);
    CHECK_FALSE(desk.model.history.enabled);
    desk.press("size_game");
    CHECK(desk.model.requested_entities == 0);
    CHECK(desk.summary().walkers == 0);
    CHECK(desk.city().columns == 64);
    CHECK(desk.model.history.enabled);
    while (desk.summary().phase == block::Phase::build) {
        desk.tick();
    }
    desk.press("play_yourself");
    CHECK(desk.shows("size_300k"));
    desk.press("start");
    CHECK_FALSE(desk.shows("size_300k"));
}

TEST_CASE("the spawns menu places and removes spawn points before the start and is gone after it") {
    Desk desk(false);
    const block::CityMap& city = desk.city();
    std::vector<Cell> sites;
    for (std::uint32_t y = 4; y + 4 < city.rows && sites.size() < 2; y += 9) {
        for (std::uint32_t x = 4; x + 4 < city.columns && sites.size() < 2; ++x) {
            if (block::preview_order(*desk.model.state.simulation,
                                     block::PlayerCommand{block::CommandKind::place_spawn, x, y, 0, 0, 0})
                    .result == block::CommandResult::accepted) {
                sites.push_back(Cell{x, y});
                x += 12;
            }
        }
    }
    REQUIRE(sites.size() == 2);
    CHECK(desk.shows("spawns"));
    desk.press("spawns");
    CHECK(desk.shows("spawn"));
    CHECK_FALSE(desk.shows("wood"));
    desk.press("spawn");
    CHECK(desk.tool() == BlockTool::spawn_point);
    desk.click(desk.screen_of(sites[0]));
    desk.click(desk.screen_of(sites[1]));
    CHECK(desk.summary().spawn_points == 2);
    CHECK(desk.summary().walls == 0);
    desk.press("remove");
    desk.click(desk.screen_of(sites[0]));
    CHECK(desk.summary().spawn_points == 1);
    CHECK(desk.summary().commands_rejected == 0);
    desk.press("start");
    CHECK(desk.summary().phase == block::Phase::defence);
    desk.press("pause");
    CHECK(desk.summary().phase == block::Phase::paused);
    CHECK_FALSE(desk.shows("spawns"));
    CHECK(desk.shows("walls"));
    CHECK(desk.summary().spawn_points == 1);
}
