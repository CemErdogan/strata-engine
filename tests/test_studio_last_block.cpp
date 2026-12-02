#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "block_placement.h"
#include "editor_model.h"
#include "sample_catalog_fixture.h"
#include "strata/core/log_buffer.h"
#include "strata/core/stopwatch.h"
#include "strata/render/debug_overlay.h"
#include "strata/render/frame_target.h"
#include "strata/render/png_writer.h"
#include "strata/render/scene_renderer.h"
#include "strata/samples/last_block.h"
#include "strata/samples_ui/last_block_hooks.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/scene_run.h"

namespace {

namespace block = strata::samples::block;
using block::CellKind;
using strata::studio::HookButton;
using strata::studio::HookKey;
using strata::studio::ViewportInput;

constexpr std::size_t primary = static_cast<std::size_t>(HookButton::primary);

struct Cell {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

struct Session {
    explicit Session(bool autoplay, std::uint32_t threads = 1, double map_cells = 64.0)
        : model(log, strata::tests::full_catalog()), hooks{strata::samples_ui::last_block_hooks()} {
        model.measure_ticks = false;
        model.playing = false;
        model.threads = threads;
        model.hooks = std::span<const strata::studio::SceneHooks>(&hooks, 1);
        const std::size_t index = strata::tests::full_catalog().index_of(block::scene_name).value();
        strata::studio::start_scene(model, index, 3, 0,
                                    {map_cells, 4.0, 10.0, 4.0, 24.0, 12.0, autoplay ? 1.0 : 0.0});
        strata::sim::ensure_simulation(strata::studio::current_scene(model), model.state);
    }

    const block::CityMap& city() const { return *block::city_of(*model.state.simulation); }
    block::Summary summary() const { return block::summarize(*model.state.simulation); }
    std::uint64_t hash() const { return *strata::sim::scene_state_hash(model.state); }

    ViewportInput at(Cell cell) const {
        ViewportInput input;
        input.hovered = true;
        input.focused = true;
        input.world_x = (static_cast<float>(cell.x) + 0.5F) * block::cell_size;
        input.world_y = (static_cast<float>(cell.y) + 0.5F) * block::cell_size;
        return input;
    }

    ViewportInput idle() const { return at(Cell{city().plaza.x, city().plaza.y}); }

    void tick(const ViewportInput& input) {
        ViewportInput stamped = input;
        stamped.hud_flags = model.hud_flags;
        strata::studio::apply_scene_hook_input(model, &stamped);
        strata::studio::step_tick(model);
    }

    strata::samples_ui::BlockTool tool() const { return strata::samples_ui::block_tool_of(model.hud_flags); }

    void select(HookKey key) {
        ViewportInput input = idle();
        input.key_pressed[static_cast<std::size_t>(key)] = true;
        tick(input);
    }

    void use(strata::samples_ui::BlockTool wanted) {
        model.hud_flags = strata::samples_ui::with_block_tool(model.hud_flags, wanted);
    }

    void click(Cell cell, bool dragged = false) {
        ViewportInput down = at(cell);
        down.button_pressed[primary] = true;
        down.button_down[primary] = true;
        down.press_world_x[primary] = down.world_x;
        down.press_world_y[primary] = down.world_y;
        tick(down);
        ViewportInput up = down;
        up.button_pressed[primary] = false;
        up.button_down[primary] = false;
        up.button_released[primary] = true;
        up.button_dragged[primary] = dragged;
        tick(up);
    }

    void place(strata::samples_ui::BlockTool wanted, Cell cell) {
        use(wanted);
        click(cell);
    }

    void order(block::PlayerCommand command) {
        command.serial = (block::decode_command(block::control_bits(*model.state.simulation)).serial + 1) %
                         block::command_serial_modulus;
        model.state.pending_input.edits.push_back(block::command_edit(block::encode_command(command)));
        strata::studio::step_tick(model);
    }

    void run(std::uint64_t ticks) {
        for (std::uint64_t tick_index = 0; tick_index < ticks; ++tick_index) {
            tick(idle());
        }
    }

    void run_into_defence(std::uint64_t ticks_after_start) {
        while (summary().phase == block::Phase::build) {
            tick(idle());
        }
        run(ticks_after_start);
    }

    void press(HookKey key, Cell cell) {
        ViewportInput input = at(cell);
        input.key_pressed[static_cast<std::size_t>(key)] = true;
        tick(input);
    }

    void drag(Cell from, Cell to) {
        ViewportInput down = at(from);
        down.button_pressed[primary] = true;
        down.button_down[primary] = true;
        down.press_world_x[primary] = down.world_x;
        down.press_world_y[primary] = down.world_y;
        tick(down);
        ViewportInput up = at(to);
        up.button_released[primary] = true;
        up.press_world_x[primary] = down.world_x;
        up.press_world_y[primary] = down.world_y;
        tick(up);
    }

    strata::core::LogBuffer log;
    strata::studio::EditorModel model;
    strata::studio::SceneHooks hooks;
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

Cell first_street_gap(const block::CityMap& city) {
    for (std::uint32_t y = 2; y + 2 < city.rows; ++y) {
        for (std::uint32_t x = 2; x + 3 < city.columns; ++x) {
            const auto solid = [&city](std::uint32_t cell_x, std::uint32_t cell_y) {
                return city.at(cell_x, cell_y) == CellKind::building || city.at(cell_x, cell_y) == CellKind::border;
            };
            if (solid(x - 1, y) && city.at(x, y) == CellKind::road && city.at(x + 1, y) == CellKind::road &&
                solid(x + 2, y) && city.at(x, y - 1) == CellKind::road && city.at(x, y + 1) == CellKind::road) {
                return Cell{x, y};
            }
        }
    }
    FAIL("the city has no street gap");
    return Cell{};
}


void save_look(const Session& session, Cell center, float scale, const ViewportInput* input, const char* name) {
    const char* directory = std::getenv("STRATA_LOOK_DIR");
    REQUIRE(directory != nullptr);
    constexpr unsigned width = 960;
    constexpr unsigned height = 720;
    const strata::sim::SceneDefinition& scene = strata::studio::current_scene(session.model);
    const strata::render::Camera camera{(static_cast<float>(center.x) + 0.5F) * block::cell_size,
                                        (static_cast<float>(center.y) + 0.5F) * block::cell_size, scale};
    strata::sim::DrawList list;
    strata::sim::collect_scene_draw_list(scene, session.model.state,
                                         strata::render::visible_world(camera, width, height), list);
    strata::studio::OverlayContext context;
    context.scene = &scene;
    context.state = &session.model.state;
    context.camera = strata::studio::HudCamera{camera, width, height};
    context.hud_flags = session.model.hud_flags;
    context.input = input;
    strata::render::DebugOverlay overlay;
    strata::samples_ui::draw_block_overlay(context, overlay);
    strata::render::FrameTarget target(width, height);
    REQUIRE(target.clear(strata::render::Rgba{scene.background.r, scene.background.g, scene.background.b, 255}));
    strata::render::SceneRenderer renderer;
    strata::render::SceneDrawOptions options;
    options.overlay = overlay.empty() ? nullptr : &overlay;
    REQUIRE(renderer.draw(target, list, camera, options));
    const auto image = target.read_back();
    REQUIRE(image);
    REQUIRE(strata::render::write_png(std::string(directory) + "/" + name + ".png", *image));
}

}
TEST_CASE("the last block hooks turn history on and keep the full benchmark table folded by default") {
    Session session(false);
    CHECK(session.model.history.enabled);
    CHECK(session.model.history.capacity == strata::samples_ui::block_history_depth);
    CHECK(session.model.state.simulation->snapshots_enabled());
    CHECK(session.model.hud_flags == strata::samples_ui::block_default_flags);
    CHECK((session.model.hud_flags & strata::samples_ui::block_flag_benchmark) == 0);
    const std::size_t other = strata::tests::full_catalog().index_of("particles").value();
    strata::studio::select_scene(session.model, other);
    CHECK_FALSE(session.model.history.enabled);
    CHECK(session.model.hud_flags == 0);
}

TEST_CASE("a horde above the rewind limit starts without history and a smaller one gets it back") {
    Session session(false);
    CHECK(session.hooks.history_entity_limit == block::rewind_walker_limit);
    session.hooks.history_entity_limit = 1000;
    const std::size_t index = strata::tests::full_catalog().index_of(block::scene_name).value();
    const std::vector<double> parameters = session.model.scene_parameters;
    strata::studio::start_scene(session.model, index, 3, 1000, parameters);
    CHECK(session.model.history.enabled);
    strata::studio::start_scene(session.model, index, 3, 2000, parameters);
    CHECK_FALSE(session.model.history.enabled);
    strata::sim::ensure_simulation(strata::studio::current_scene(session.model), session.model.state);
    CHECK_FALSE(session.model.state.simulation->snapshots_enabled());
    CHECK(session.model.state.entity_count == 2000);
    strata::studio::HudOutput smaller;
    smaller.restart_entities = 800;
    strata::studio::apply_hud_output(session.model, smaller);
    CHECK(session.model.requested_entities == 800);
    CHECK(session.model.history.enabled);
    CHECK(session.model.history.capacity == strata::samples_ui::block_history_depth);
    strata::sim::ensure_simulation(strata::studio::current_scene(session.model), session.model.state);
    CHECK(session.model.state.simulation->snapshots_enabled());
    CHECK(session.model.state.entity_count == 800);
    strata::studio::HudOutput larger;
    larger.restart_entities = 2000;
    strata::studio::apply_hud_output(session.model, larger);
    CHECK_FALSE(session.model.history.enabled);
    strata::studio::set_history_enabled(session.model, true);
    CHECK(session.model.history.enabled);
    strata::studio::restart_scene(session.model);
    CHECK_FALSE(session.model.history.enabled);
    strata::studio::apply_hud_output(session.model, smaller);
    CHECK(session.model.history.enabled);
}

TEST_CASE("the scene lists its own bindings and leaves pause, step, restart and threads to the editor") {
    const strata::studio::SceneHooks& hooks = strata::samples_ui::last_block_hooks();
    CHECK(hooks.bindings.size() == 7);
    std::set<std::string> keys;
    for (const strata::studio::HookBinding& binding : hooks.bindings) {
        CHECK_FALSE(binding.key.empty());
        CHECK_FALSE(binding.action.empty());
        keys.insert(std::string(binding.key));
    }
    CHECK(keys.size() == hooks.bindings.size());
    CHECK(hooks.claims_primary_button);
    CHECK(hooks.history_keys);
    CHECK(hooks.resume_after_scrub);
}

TEST_CASE("the tool keys pick a tool, pick none when pressed again, and never send an order") {
    using strata::samples_ui::BlockTool;
    Session session(false);
    CHECK(session.tool() == BlockTool::wood_wall);
    session.select(HookKey::two);
    CHECK(session.tool() == BlockTool::brick_wall);
    session.select(HookKey::three);
    CHECK(session.tool() == BlockTool::gunner);
    session.select(HookKey::four);
    CHECK(session.tool() == BlockTool::rocketeer);
    session.select(HookKey::x);
    CHECK(session.tool() == BlockTool::remove_wall);
    session.select(HookKey::one);
    CHECK(session.tool() == BlockTool::wood_wall);
    session.select(HookKey::one);
    CHECK(session.tool() == BlockTool::none);
    CHECK(session.summary().commands_accepted + session.summary().commands_rejected == 0);
    CHECK((session.model.hud_flags & strata::samples_ui::block_flag_benchmark) == 0);
}

TEST_CASE("a click uses the picked tool at the pointer and the begin key starts the defence") {
    using strata::samples_ui::BlockTool;
    Session session(false);
    const block::CityMap& city = session.city();
    const Cell gap = first_street_gap(city);
    const std::vector<Cell> roofs = cells_of_kind(city, CellKind::building);
    session.click(gap);
    CHECK(session.summary().last_result == block::CommandResult::accepted);
    CHECK(session.summary().walls_used == 1);
    session.place(BlockTool::gunner, roofs[0]);
    session.place(BlockTool::rocketeer, roofs[1]);
    session.run(1);
    CHECK(session.summary().units_by_kind[block::gunner_kind] == 1);
    CHECK(session.summary().units_by_kind[block::rocketeer_kind] == 1);
    session.place(BlockTool::remove_wall, gap);
    CHECK(session.summary().walls_used == 0);
    session.place(BlockTool::gunner, Cell{city.core.x, city.core.y});
    CHECK(session.summary().last_result == block::CommandResult::outside);
    const std::uint32_t orders = session.summary().commands_accepted + session.summary().commands_rejected;
    session.use(BlockTool::wood_wall);
    session.click(gap, true);
    session.use(BlockTool::none);
    session.click(gap);
    ViewportInput outside = session.at(gap);
    outside.world_x = -50.0F;
    outside.button_released[primary] = true;
    outside.press_world_x[primary] = -50.0F;
    session.use(BlockTool::wood_wall);
    session.tick(outside);
    ViewportInput modified = session.at(gap);
    modified.button_released[primary] = true;
    modified.press_world_x[primary] = modified.world_x;
    modified.press_world_y[primary] = modified.world_y;
    modified.modifier_down = true;
    session.tick(modified);
    CHECK(session.summary().commands_accepted + session.summary().commands_rejected == orders);
    CHECK(session.summary().walls_used == 0);
    CHECK(session.summary().phase == block::Phase::build);
    session.press(HookKey::b, gap);
    CHECK(session.summary().phase == block::Phase::defence);
    session.click(gap);
    CHECK(session.summary().commands_accepted + session.summary().commands_rejected == orders + 1);
    CHECK(session.summary().walls_used == 0);
}

TEST_CASE("dragging a unit with the primary button moves it and a click on it does nothing") {
    using strata::samples_ui::BlockTool;
    Session session(false);
    const std::vector<Cell> roofs = cells_of_kind(session.city(), CellKind::building);
    session.place(BlockTool::gunner, roofs[0]);
    session.run(1);
    const std::uint32_t accepted = session.summary().commands_accepted;
    session.drag(roofs[0], roofs[0]);
    CHECK(session.summary().commands_accepted == accepted);
    CHECK(session.summary().commands_rejected == 0);
    session.drag(roofs[0], roofs[6]);
    const std::vector<block::UnitView> units = block::units_of(*session.model.state.simulation);
    REQUIRE(units.size() == 1);
    CHECK(units[0].x == roofs[6].x);
    CHECK(units[0].y == roofs[6].y);
    CHECK(units[0].redeploy == 0);
    CHECK(session.summary().commands_accepted == accepted + 1);
}

TEST_CASE("a click on a unit picks it, the next click moves it, and a second click on it lets go") {
    using strata::samples_ui::BlockTool;
    Session session(false);
    const std::vector<Cell> roofs = cells_of_kind(session.city(), CellKind::building);
    session.place(BlockTool::gunner, roofs[0]);
    session.place(BlockTool::gunner, roofs[3]);
    session.run(1);
    REQUIRE(session.summary().units == 2);
    const std::uint32_t accepted = session.summary().commands_accepted;
    session.click(roofs[0]);
    CHECK(session.tool() == BlockTool::move_unit);
    CHECK(strata::samples_ui::block_pick_of(session.model.hud_flags).x == roofs[0].x);
    CHECK(strata::samples_ui::block_pick_of(session.model.hud_flags).y == roofs[0].y);
    session.click(roofs[0]);
    CHECK(session.tool() == BlockTool::none);
    session.click(roofs[0]);
    session.click(roofs[3]);
    CHECK(session.tool() == BlockTool::move_unit);
    CHECK(strata::samples_ui::block_pick_of(session.model.hud_flags).x == roofs[3].x);
    CHECK(session.summary().commands_accepted == accepted);
    session.click(roofs[7]);
    CHECK(session.tool() == BlockTool::none);
    CHECK(session.summary().commands_accepted == accepted + 1);
    std::uint32_t moved = 0;
    for (const block::UnitView& unit : block::units_of(*session.model.state.simulation)) {
        moved += unit.x == roofs[7].x && unit.y == roofs[7].y ? 1U : 0U;
        CHECK_FALSE((unit.x == roofs[3].x && unit.y == roofs[3].y));
    }
    CHECK(moved == 1);
    session.click(roofs[0]);
    REQUIRE(session.tool() == BlockTool::move_unit);
    ViewportInput cancel = session.idle();
    cancel.button_pressed[static_cast<std::size_t>(HookButton::secondary)] = true;
    session.tick(cancel);
    CHECK(session.tool() == BlockTool::none);
    session.click(roofs[0]);
    session.order(block::PlayerCommand{block::CommandKind::new_game, 0, 0, 0, 0, 0});
    session.run(1);
    CHECK(session.tool() == BlockTool::none);
}

TEST_CASE("the picked tool is dropped when the phase no longer allows it") {
    using strata::samples_ui::BlockMenu;
    using strata::samples_ui::BlockTool;
    Session session(false);
    CHECK(strata::samples_ui::block_menu_of(session.model.hud_flags) == BlockMenu::walls);
    session.select(HookKey::x);
    CHECK(session.tool() == BlockTool::remove_wall);
    session.select(HookKey::three);
    CHECK(session.tool() == BlockTool::gunner);
    CHECK(strata::samples_ui::block_menu_of(session.model.hud_flags) == BlockMenu::units);
    session.press(HookKey::b, Cell{0, 0});
    session.run(1);
    REQUIRE(session.summary().phase == block::Phase::defence);
    CHECK(session.tool() == BlockTool::none);
    session.select(HookKey::one);
    CHECK(session.tool() == BlockTool::none);
    session.press(HookKey::b, Cell{0, 0});
    REQUIRE(session.summary().phase == block::Phase::paused);
    session.select(HookKey::x);
    CHECK(session.tool() == BlockTool::none);
    session.select(HookKey::two);
    CHECK(session.tool() == BlockTool::brick_wall);
    Session scripted(true);
    scripted.run(1);
    CHECK(scripted.tool() == BlockTool::none);
    CHECK(strata::samples_ui::block_menu_of(scripted.model.hud_flags) == BlockMenu::none);
}

TEST_CASE("a press on a unit is kept for the scene and any other press is left to pan the camera") {
    using strata::samples_ui::BlockTool;
    using strata::studio::primary_drag_pans_camera;
    Session session(false);
    const std::vector<Cell> roofs = cells_of_kind(session.city(), CellKind::building);
    session.place(BlockTool::gunner, roofs[0]);
    session.run(1);
    const strata::studio::SceneHooks& hooks = strata::samples_ui::last_block_hooks();
    REQUIRE(hooks.claims_primary_press != nullptr);
    const ViewportInput on_unit = session.at(roofs[0]);
    const ViewportInput on_ground = session.at(roofs[9]);
    CHECK(hooks.claims_primary_press(session.model.state, on_unit.world_x, on_unit.world_y));
    CHECK_FALSE(hooks.claims_primary_press(session.model.state, on_ground.world_x, on_ground.world_y));
    CHECK_FALSE(hooks.claims_primary_press(session.model.state, -40.0F, -40.0F));
    Session scripted(true);
    scripted.run(180);
    const std::vector<block::UnitView> units = block::units_of(*scripted.model.state.simulation);
    REQUIRE_FALSE(units.empty());
    const ViewportInput scripted_unit = scripted.at(Cell{units[0].x, units[0].y});
    CHECK_FALSE(hooks.claims_primary_press(scripted.model.state, scripted_unit.world_x, scripted_unit.world_y));
    CHECK(primary_drag_pans_camera(false, false, false));
    CHECK_FALSE(primary_drag_pans_camera(true, false, false));
    CHECK_FALSE(primary_drag_pans_camera(true, false, true));
    CHECK(primary_drag_pans_camera(true, true, false));
    CHECK_FALSE(primary_drag_pans_camera(true, true, true));
}

TEST_CASE("the order preview gives the result the order then gets") {
    Session session(false);
    const block::CityMap& city = session.city();
    const std::array<block::CommandKind, 7> kinds = {block::CommandKind::place_wood_wall,
                                                     block::CommandKind::place_brick_wall,
                                                     block::CommandKind::place_gunner,
                                                     block::CommandKind::place_rocketeer,
                                                     block::CommandKind::remove_wall,
                                                     block::CommandKind::place_spawn,
                                                     block::CommandKind::remove_spawn};
    std::set<block::CommandResult> seen;
    const auto compare = [&](std::uint32_t first, std::uint32_t count) {
        for (std::uint32_t step = first; step < first + count; ++step) {
            const std::uint32_t x = (step * 37U + 5U) % city.columns;
            const std::uint32_t y = (step * 53U + 11U) % city.rows;
            const block::PlayerCommand command{kinds[step % kinds.size()], x, y, 0, 0, 0};
            const block::OrderPreview preview = block::preview_order(*session.model.state.simulation, command);
            session.order(command);
            REQUIRE(session.summary().last_result == preview.result);
            seen.insert(preview.result);
        }
    };
    compare(0, 400);
    CHECK(seen.contains(block::CommandResult::accepted));
    CHECK(seen.contains(block::CommandResult::outside));
    CHECK(seen.contains(block::CommandResult::no_budget));
    session.order(block::PlayerCommand{block::CommandKind::start_defence, 0, 0, 0, 0, 0});
    session.order(block::PlayerCommand{block::CommandKind::call_horde, 0, 0, 0, 0, 0});
    session.run(240);
    seen.clear();
    compare(400, 60);
    CHECK(seen == std::set<block::CommandResult>{block::CommandResult::wrong_phase});
    session.order(block::PlayerCommand{block::CommandKind::pause_defence, 0, 0, 0, 0, 0});
    REQUIRE(session.summary().phase == block::Phase::paused);
    seen.clear();
    compare(460, 400);
    CHECK(seen.contains(block::CommandResult::wrong_phase));
    CHECK(seen.size() >= 3);
    const std::vector<block::UnitView> units = block::units_of(*session.model.state.simulation);
    REQUIRE(units.size() >= 2);
    const std::vector<Cell> roofs = cells_of_kind(city, CellKind::building);
    const std::array<block::PlayerCommand, 3> moves = {
        block::PlayerCommand{block::CommandKind::move_unit, units[1].x, units[1].y, units[0].x, units[0].y, 0},
        block::PlayerCommand{block::CommandKind::move_unit, city.core.x, city.core.y, units[0].x, units[0].y, 0},
        block::PlayerCommand{block::CommandKind::move_unit, roofs[0].x, roofs[0].y, city.core.x, city.core.y, 0}};
    for (const block::PlayerCommand& move : moves) {
        const block::OrderPreview preview = block::preview_order(*session.model.state.simulation, move);
        session.order(move);
        CHECK(session.summary().last_result == preview.result);
    }
}

TEST_CASE("the pointer shows where the tool would land and whether the order would be taken") {
    using strata::samples_ui::BlockTool;
    Session session(false);
    const block::CityMap& city = session.city();
    const Cell gap = first_street_gap(city);
    const std::vector<Cell> roofs = cells_of_kind(city, CellKind::building);
    const std::uint64_t before = session.hash();
    const auto overlay_at = [&session](const ViewportInput& input) {
        strata::studio::OverlayContext context;
        context.scene = &strata::studio::current_scene(session.model);
        context.state = &session.model.state;
        context.hud_flags = session.model.hud_flags;
        context.input = &input;
        strata::render::DebugOverlay overlay;
        strata::samples_ui::draw_block_overlay(context, overlay);
        return overlay;
    };
    const auto red_of = [](const strata::render::DebugOverlay& overlay) {
        REQUIRE_FALSE(overlay.lines.empty());
        return overlay.lines.front().color.r;
    };
    const strata::render::DebugOverlay allowed = overlay_at(session.at(gap));
    const strata::render::DebugOverlay refused = overlay_at(session.at(roofs[0]));
    CHECK(session.hash() == before);
    CHECK(session.model.state.pending_input.empty());
    CHECK(red_of(allowed) < 200);
    CHECK(red_of(refused) == 255);
    CHECK(refused.lines.size() > allowed.lines.size());
    ViewportInput away = session.at(gap);
    away.hovered = false;
    const std::size_t roads = overlay_at(away).lines.size();
    CHECK(roads > 20);
    CHECK(roads < allowed.lines.size());
    session.use(BlockTool::none);
    CHECK(overlay_at(session.at(gap)).lines.size() == roads);
    session.use(BlockTool::gunner);
    const std::size_t with_reach = overlay_at(session.at(roofs[0])).lines.size();
    CHECK(with_reach > allowed.lines.size() + 30);
    session.click(roofs[0]);
    session.run(1);
    REQUIRE(session.summary().units == 1);
    ViewportInput carrying = session.at(roofs[6]);
    carrying.button_down[primary] = true;
    carrying.press_world_x[primary] = session.at(roofs[0]).world_x;
    carrying.press_world_y[primary] = session.at(roofs[0]).world_y;
    const strata::render::DebugOverlay carried = overlay_at(carrying);
    bool has_arrow = false;
    for (const strata::render::DebugLine& line : carried.lines) {
        has_arrow = has_arrow || line.arrow_head;
    }
    CHECK(has_arrow);
    session.press(HookKey::b, gap);
    session.use(BlockTool::wood_wall);
    CHECK(overlay_at(session.at(gap)).empty());
    CHECK_FALSE(overlay_at(session.at(roofs[0])).empty());
    Session scripted(true);
    strata::studio::OverlayContext context;
    context.scene = &strata::studio::current_scene(scripted.model);
    context.state = &scripted.model.state;
    context.hud_flags = scripted.model.hud_flags;
    const ViewportInput input = scripted.at(first_street_gap(scripted.city()));
    context.input = &input;
    strata::render::DebugOverlay overlay;
    strata::samples_ui::draw_block_overlay(context, overlay);
    CHECK(overlay.empty());
    CHECK(session.hash() != before);
}

TEST_CASE("while the scripted defence plays only the new game and horde keys are taken") {
    using strata::samples_ui::BlockTool;
    Session session(true);
    session.run_into_defence(40);
    CHECK(session.summary().autoplay);
    CHECK(session.summary().phase == block::Phase::defence);
    const std::uint32_t orders = session.summary().commands_accepted + session.summary().commands_rejected;
    const std::vector<Cell> roofs = cells_of_kind(session.city(), CellKind::building);
    session.place(BlockTool::gunner, roofs.back());
    session.press(HookKey::b, roofs.back());
    CHECK(session.summary().commands_accepted + session.summary().commands_rejected == orders);
    session.press(HookKey::n, roofs.back());
    session.run(1);
    block::Summary summary = session.summary();
    CHECK_FALSE(summary.autoplay);
    CHECK(summary.phase == block::Phase::build);
    CHECK(summary.units == 0);
    CHECK(summary.walls == 0);
    session.place(BlockTool::gunner, roofs.back());
    session.run(1);
    CHECK(session.summary().units == 1);
}

TEST_CASE("the horde key works in the scripted run too and never displaces a scripted order") {
    Session session(true);
    session.run_into_defence(40);
    REQUIRE(session.summary().autoplay);
    REQUIRE(session.summary().phase == block::Phase::defence);
    const std::uint32_t accepted = session.summary().commands_accepted;
    session.press(HookKey::z, Cell{0, 0});
    CHECK(session.summary().commands_accepted == accepted + 1);
    CHECK(session.summary().last_result == block::CommandResult::accepted);
    CHECK(session.summary().autoplay);
    const std::span<const block::ScriptedCommand> plan = block::scripted_plan_of(*session.model.state.simulation);
    const block::ScriptedCommand* next = nullptr;
    for (const block::ScriptedCommand& entry : plan) {
        if (next == nullptr && entry.tick > session.model.state.tick) {
            next = &entry;
        }
    }
    REQUIRE(next != nullptr);
    while (session.model.state.tick < next->tick) {
        session.run(1);
    }
    REQUIRE(block::scripted_order_is_due(*session.model.state.simulation, session.model.state.tick));
    const std::uint32_t orders = session.summary().commands_accepted + session.summary().commands_rejected;
    session.press(HookKey::z, Cell{0, 0});
    CHECK(session.summary().commands_accepted + session.summary().commands_rejected == orders + 1);
    const block::PlayerCommand taken = block::decode_command(block::control_bits(*session.model.state.simulation));
    CHECK(taken.kind == next->command.kind);
    Session manual(false);
    manual.press(HookKey::z, Cell{0, 0});
    CHECK(manual.summary().last_result == block::CommandResult::wrong_phase);
}

TEST_CASE("a wall laid by hand on a drawn horde road gathers the horde of that gate") {
    using strata::samples_ui::BlockTool;
    Session session(false, 10, 192.0);
    const block::CityMap& city = session.city();
    const std::vector<std::vector<std::uint32_t>> roads = block::gate_roads_of(*session.model.state.simulation);
    REQUIRE(roads.size() == city.gates.size());
    const std::vector<std::uint32_t>& road = roads[1];
    REQUIRE(road.size() > 40);
    CHECK((block::flow_cells_of(*session.model.state.simulation)[road.back()] & block::cell_core) != 0);
    bool laid = false;
    std::uint32_t pieces = 0;
    const std::vector<std::uint8_t> cells = block::flow_cells_of(*session.model.state.simulation);
    for (std::size_t step = road.size() / 3; step < road.size() && !laid; ++step) {
        const block::WallSpan street = block::choose_wall_span(block::CellGrid{cells, city.columns, city.rows}, city,
                                                               road[step] % city.columns, road[step] / city.columns);
        if (!street.valid || street.occupied) {
            continue;
        }
        for (std::uint32_t y = street.cells.y; y < street.cells.y + street.cells.height; ++y) {
            for (std::uint32_t x = street.cells.x; x < street.cells.x + street.cells.width; ++x) {
                session.click(Cell{x, y});
                ++pieces;
            }
        }
        laid = session.summary().walls == pieces;
    }
    REQUIRE(laid);
    session.press(HookKey::b, Cell{0, 0});
    session.press(HookKey::z, Cell{0, 0});
    REQUIRE(session.summary().last_result == block::CommandResult::accepted);
    std::uint32_t most_pressing = 0;
    std::uint64_t ticks = 0;
    while (ticks < 3600 && most_pressing < 6) {
        session.run(20);
        ticks += 20;
        most_pressing = std::max(most_pressing, session.summary().pressing);
    }
    INFO("ticks " << ticks);
    CHECK(most_pressing >= 6);
    CHECK(pieces >= 2);
    CHECK(session.summary().walls == pieces);
    CHECK(session.summary().breaches == 0);
}

TEST_CASE("the overlay keys change the flags and never the simulation") {
    using strata::samples_ui::block_flag_benchmark;
    using strata::samples_ui::block_flag_controls;
    using strata::samples_ui::block_flag_debug_layers;
    Session session(false);
    const std::uint64_t before = session.hash();
    ViewportInput input = session.idle();
    input.key_pressed[static_cast<std::size_t>(HookKey::v)] = true;
    strata::studio::apply_scene_hook_input(session.model, &input);
    CHECK((session.model.hud_flags & block_flag_benchmark) != 0);
    input = session.idle();
    input.key_pressed[static_cast<std::size_t>(HookKey::g)] = true;
    strata::studio::apply_scene_hook_input(session.model, &input);
    CHECK((session.model.hud_flags & block_flag_debug_layers) != 0);
    input = session.idle();
    input.key_pressed[static_cast<std::size_t>(HookKey::h)] = true;
    input.modifier_down = true;
    strata::studio::apply_scene_hook_input(session.model, &input);
    CHECK((session.model.hud_flags & block_flag_controls) == 0);
    input.modifier_down = false;
    strata::studio::apply_scene_hook_input(session.model, &input);
    CHECK((session.model.hud_flags & block_flag_controls) != 0);
    CHECK(session.model.state.pending_input.empty());
    CHECK(session.hash() == before);
}

TEST_CASE("the debug layers are drawn only when their flag is set and leave the hash alone") {
    Session session(true);
    session.run(120);
    const std::uint64_t before = session.hash();
    strata::studio::OverlayContext context;
    context.scene = &strata::studio::current_scene(session.model);
    context.state = &session.model.state;
    context.camera.camera = strata::render::fit_camera(256.0F, 256.0F, 800, 800, 0.04F);
    context.camera.target_width = 800;
    context.camera.target_height = 800;
    strata::render::DebugOverlay overlay;
    strata::samples_ui::draw_block_overlay(context, overlay);
    CHECK(overlay.empty());
    context.hud_flags = strata::samples_ui::block_flag_debug_layers;
    strata::samples_ui::draw_block_overlay(context, overlay);
    CHECK(overlay.lines.size() > 200);
    CHECK(session.hash() == before);
}

TEST_CASE("the benchmark readout carries the hash, the entity count and the snapshot numbers") {
    Session session(true);
    session.run(300);
    const strata::studio::HudReadout readout = strata::studio::hud_readout_of(session.model);
    CHECK(readout.has_state_hash);
    CHECK(readout.state_hash == session.hash());
    CHECK(readout.entities == *strata::sim::scene_entity_count(session.model.state));
    CHECK(readout.history.enabled);
    CHECK(readout.history.occupancy > 100);
    REQUIRE(readout.snapshot.available);
    CHECK(readout.snapshot.dirty_chunk_ratio > 0.0);
    CHECK(readout.snapshot.dirty_chunk_ratio <= 1.0);
    CHECK(readout.snapshot.slot_bytes >= readout.snapshot.copied_bytes);
    CHECK(readout.snapshot.copied_bytes > 0);
}

TEST_CASE("holding the rewind key scrubs back and releasing it resumes from the rewound tick") {
    Session session(true);
    std::vector<std::uint64_t> hashes{session.hash()};
    for (int tick = 0; tick < 400; ++tick) {
        session.run(1);
        hashes.push_back(session.hash());
    }
    session.model.playing = true;
    ViewportInput hold = session.idle();
    hold.key_down[static_cast<std::size_t>(HookKey::left)] = true;
    for (int frame = 0; frame < 90; ++frame) {
        strata::studio::apply_scene_hook_input(session.model, &hold);
    }
    CHECK(session.model.state.tick == 310);
    CHECK_FALSE(session.model.playing);
    CHECK(session.hash() == hashes[310]);
    CHECK(strata::studio::hud_readout_of(session.model).history.rewound);
    const ViewportInput released = session.idle();
    strata::studio::apply_scene_hook_input(session.model, &released);
    CHECK(session.model.playing);
    CHECK(session.model.replay.high_water == 310);
    CHECK_FALSE(strata::studio::hud_readout_of(session.model).history.rewound);
    for (int frame = 0; frame < 91; ++frame) {
        strata::studio::apply_scene_hook_input(session.model, &released);
        strata::studio::advance_real_time(session.model, 1.0 / 60.0 + 1.0e-6);
    }
    CHECK(session.model.state.tick == 401);
    session.model.playing = false;
    REQUIRE(strata::studio::rewind_to_tick(session.model, 400));
    CHECK(session.hash() == hashes[400]);
}

TEST_CASE("orders given after the rewound tick are forgotten when play resumes") {
    Session session(true);
    session.run_into_defence(60);
    const std::uint64_t before_call = session.model.state.tick;
    session.press(HookKey::z, Cell{0, 0});
    REQUIRE(session.summary().last_result == block::CommandResult::accepted);
    session.run(120);
    const std::uint32_t accepted_with_call = session.summary().commands_accepted;
    session.model.playing = true;
    ViewportInput hold = session.idle();
    hold.key_down[static_cast<std::size_t>(HookKey::left)] = true;
    while (session.model.state.tick > before_call - 10) {
        strata::studio::apply_scene_hook_input(session.model, &hold);
    }
    const std::uint32_t accepted_before_call = session.summary().commands_accepted;
    CHECK(accepted_before_call < accepted_with_call);
    const ViewportInput released = session.idle();
    strata::studio::apply_scene_hook_input(session.model, &released);
    REQUIRE(session.model.playing);
    for (const strata::sim::InputFrame& frame : session.model.replay.input_log) {
        CHECK(frame.tick < session.model.state.tick);
    }
    Session twin(true);
    while (twin.model.state.tick < before_call + 121) {
        twin.run(1);
    }
    for (int frame = 0; frame < 400 && session.model.state.tick < before_call + 121; ++frame) {
        strata::studio::apply_scene_hook_input(session.model, &released);
        strata::studio::advance_real_time(session.model, 1.0 / 60.0 + 1.0e-6);
    }
    REQUIRE(session.model.state.tick == before_call + 121);
    CHECK(session.summary().spawned == twin.summary().spawned);
    CHECK(session.hash() == twin.hash());
}

TEST_CASE("a game that waits for orders spends a tick only when one arrives") {
    using strata::samples_ui::BlockTool;
    Session session(false);
    session.model.playing = true;
    const std::uint64_t start = session.model.state.tick;
    const auto frames = [&session](int count) {
        for (int frame = 0; frame < count; ++frame) {
            strata::studio::advance_real_time(session.model, 1.0 / 60.0 + 1.0e-6);
        }
    };
    frames(120);
    CHECK(session.model.state.tick == start);
    CHECK(strata::studio::scene_waits_for_input(session.model));
    const std::vector<Cell> roofs = cells_of_kind(session.city(), CellKind::building);
    session.model.state.pending_input.edits.push_back(block::command_edit(
        block::encode_command(block::PlayerCommand{block::CommandKind::place_gunner, roofs[0].x, roofs[0].y, 0, 0, 1})));
    frames(120);
    CHECK(session.model.state.tick == start + 1);
    CHECK(session.summary().units == 1);
    session.model.state.pending_input.edits.push_back(
        block::command_edit(block::encode_command(block::PlayerCommand{block::CommandKind::start_defence, 0, 0, 0, 0, 2})));
    frames(60);
    CHECK(session.summary().phase == block::Phase::defence);
    CHECK(session.model.state.tick == start + 61);
    session.model.state.pending_input.edits.push_back(
        block::command_edit(block::encode_command(block::PlayerCommand{block::CommandKind::pause_defence, 0, 0, 0, 0, 3})));
    frames(600);
    CHECK(session.summary().phase == block::Phase::paused);
    const std::uint64_t paused_at = session.model.state.tick;
    CHECK(paused_at <= start + 63);
    ViewportInput hold = session.idle();
    hold.key_down[static_cast<std::size_t>(HookKey::left)] = true;
    for (int frame = 0; frame < 20; ++frame) {
        strata::studio::apply_scene_hook_input(session.model, &hold);
    }
    CHECK(session.model.state.tick == paused_at - 20);
    CHECK(session.summary().phase == block::Phase::defence);
    Session scripted(true);
    scripted.model.playing = true;
    for (int frame = 0; frame < 30; ++frame) {
        strata::studio::advance_real_time(scripted.model, 1.0 / 60.0 + 1.0e-6);
    }
    CHECK(scripted.model.state.tick == 30);
    CHECK_FALSE(strata::studio::scene_waits_for_input(scripted.model));
}

TEST_CASE("the rewind key steps a large horde back one tick per frame to the hashes it had") {
    Session session(true, 10, 192.0);
    session.run_into_defence(10);
    for (int call = 0; call < 6; ++call) {
        session.press(HookKey::z, Cell{0, 0});
        session.run(20);
    }
    session.run(520);
    std::vector<std::uint64_t> hashes;
    const std::uint64_t first = session.model.state.tick;
    hashes.push_back(session.hash());
    for (int tick = 0; tick < 150; ++tick) {
        session.run(1);
        hashes.push_back(session.hash());
    }
    REQUIRE(session.summary().walkers > 5000);
    session.model.playing = true;
    ViewportInput hold = session.idle();
    hold.key_down[static_cast<std::size_t>(HookKey::left)] = true;
    for (int frame = 1; frame <= 120; ++frame) {
        strata::studio::apply_scene_hook_input(session.model, &hold);
        REQUIRE(session.model.state.tick == first + 150 - static_cast<std::uint64_t>(frame));
    }
    CHECK(session.hash() == hashes[30]);
    CHECK(session.summary().walkers > 5000);
}

TEST_CASE("a unit moved after a rewind replaces the discarded future") {
    Session session(false);
    const std::vector<Cell> roofs = cells_of_kind(session.city(), CellKind::building);
    session.place(strata::samples_ui::BlockTool::gunner, roofs[0]);
    session.press(HookKey::b, roofs[0]);
    std::vector<std::uint64_t> hashes(session.model.state.tick + 1, 0);
    hashes.back() = session.hash();
    while (session.model.state.tick < 300) {
        session.run(1);
        hashes.push_back(session.hash());
    }
    ViewportInput hold = session.idle();
    hold.key_down[static_cast<std::size_t>(HookKey::left)] = true;
    for (int frame = 0; frame < 100; ++frame) {
        strata::studio::apply_scene_hook_input(session.model, &hold);
    }
    REQUIRE(session.model.state.tick == 200);
    CHECK(session.hash() == hashes[200]);
    session.drag(roofs[0], roofs[8]);
    const strata::studio::HudReadout readout = strata::studio::hud_readout_of(session.model);
    CHECK(readout.history.high_water == session.model.state.tick);
    CHECK_FALSE(readout.history.rewound);
    while (session.model.state.tick < 300) {
        session.run(1);
    }
    CHECK(session.hash() != hashes[300]);
    const std::vector<block::UnitView> units = block::units_of(*session.model.state.simulation);
    REQUIRE(units.size() == 1);
    CHECK(units[0].x == roofs[8].x);
    CHECK(units[0].y == roofs[8].y);
}

TEST_CASE("snapshot cost of the stress scene", "[.measure]") {
    for (const std::uint32_t walkers : {50000U, 200000U}) {
        for (const strata::ecs::SnapshotMode mode : {strata::ecs::SnapshotMode::dirty, strata::ecs::SnapshotMode::full}) {
            strata::core::LogBuffer log;
            strata::studio::EditorModel model(log, strata::tests::full_catalog());
            const strata::studio::SceneHooks hooks = strata::samples_ui::last_block_hooks();
            model.measure_ticks = false;
            model.playing = false;
            model.threads = 10;
            model.hooks = std::span<const strata::studio::SceneHooks>(&hooks, 1);
            model.history.mode = mode;
            const std::size_t index = strata::tests::full_catalog().index_of(block::scene_name).value();
            strata::studio::start_scene(model, index, 1, walkers, {});
            strata::studio::set_history_mode(model, mode);
            for (int tick = 0; tick < 400; ++tick) {
                strata::studio::step_tick(model);
            }
            double take_ms = 0.0;
            double ratio = 0.0;
            double copied = 0.0;
            double slot = 0.0;
            constexpr int samples = 200;
            for (int tick = 0; tick < samples; ++tick) {
                strata::studio::step_tick(model);
                const strata::ecs::SnapshotRing* ring = model.state.simulation->snapshot_ring();
                const strata::ecs::SnapshotSlotStats& newest = ring->slot_stats(ring->occupancy() - 1);
                const strata::core::Stopwatch stopwatch;
                static_cast<void>(model.state.simulation->take_snapshot());
                take_ms += stopwatch.elapsed_ms();
                ratio += newest.dirty_chunk_ratio();
                copied += static_cast<double>(newest.copied_bytes());
                slot += static_cast<double>(newest.slot_bytes());
            }
            const strata::studio::HudReadout readout = strata::studio::hud_readout_of(model);
            std::printf("walkers=%u mode=%s take_ms_mean=%.3f dirty_chunk_ratio=%.3f copied_mb=%.2f slot_mb=%.2f "
                        "ring_live_mb=%.1f occupancy=%u\n",
                        walkers, mode == strata::ecs::SnapshotMode::dirty ? "dirty" : "full", take_ms / samples,
                        ratio / samples, copied / samples / 1.0e6, slot / samples / 1.0e6,
                        static_cast<double>(readout.history.live_bytes) / 1.0e6, readout.history.occupancy);
        }
    }
}

TEST_CASE("pictures of the pointer feedback", "[.look]") {
    using strata::samples_ui::BlockTool;
    Session session(false);
    const block::CityMap& city = session.city();
    const Cell gap = first_street_gap(city);
    const Cell roof{gap.x + 3, gap.y};
    const ViewportInput over_gap = session.at(gap);
    save_look(session, gap, 9.0F, &over_gap, "ghost_wall_allowed");
    const ViewportInput over_roof = session.at(roof);
    save_look(session, gap, 9.0F, &over_roof, "ghost_wall_refused");
    session.use(BlockTool::gunner);
    save_look(session, gap, 5.0F, &over_roof, "ghost_gunner");
    session.click(roof);
    session.use(BlockTool::wood_wall);
    session.click(gap);
    session.run(1);
    ViewportInput carrying = session.at(Cell{gap.x - 3, gap.y + 2});
    carrying.button_down[primary] = true;
    carrying.press_world_x[primary] = over_roof.world_x;
    carrying.press_world_y[primary] = over_roof.world_y;
    save_look(session, gap, 5.0F, &carrying, "carrying_a_unit");
}

TEST_CASE("pictures of the hordes at the scripted barricades", "[.look]") {
    Session session(true, 10, 192.0);
    std::uint64_t guard = 0;
    while (session.summary().pressing < 12 && guard < 6000) {
        session.run(1);
        ++guard;
    }
    std::printf("tick=%llu pressing=%u walkers=%u walls=%u\n",
                static_cast<unsigned long long>(session.model.state.tick), session.summary().pressing,
                session.summary().walkers, session.summary().walls);
    std::uint32_t index = 0;
    for (const block::WallView& wall : block::walls_of(*session.model.state.simulation)) {
        char name[48];
        std::snprintf(name, sizeof(name), "barricade_%u", index);
        save_look(session, Cell{wall.cells.x, wall.cells.y}, 7.0F, nullptr, name);
        ++index;
    }
    save_look(session, Cell{96, 96}, 0.9F, nullptr, "barricades_whole_city");
}

TEST_CASE("pictures of a called horde at the scripted barricades", "[.look]") {
    Session session(true, 10, 192.0);
    while (session.summary().phase != block::Phase::defence) {
        session.run(1);
    }
    session.press(HookKey::z, Cell{0, 0});
    session.run(40);
    session.press(HookKey::z, Cell{0, 0});
    std::uint32_t best = 0;
    for (std::uint32_t step = 0; step < 40; ++step) {
        session.run(60);
        const block::Summary summary = session.summary();
        std::printf("tick=%llu pressing=%u walkers=%u walls=%u kills=%llu around=%u breaches=%llu\n",
                    static_cast<unsigned long long>(session.model.state.tick), summary.pressing, summary.walkers,
                    summary.walls, static_cast<unsigned long long>(summary.kills), summary.going_around,
                    static_cast<unsigned long long>(summary.breaches));
        if (summary.pressing > best + 20) {
            best = summary.pressing;
            std::uint32_t index = 0;
            for (const block::WallView& wall : block::walls_of(*session.model.state.simulation)) {
                char name[48];
                std::snprintf(name, sizeof(name), "horde_%u_at_%u", index, best);
                save_look(session, Cell{wall.cells.x, wall.cells.y}, 7.0F, nullptr, name);
                ++index;
            }
        }
    }
}

TEST_CASE("pictures of a street that is only half closed", "[.look]") {
    using strata::samples_ui::BlockTool;
    Session session(false, 10, 192.0);
    const block::CityMap& city = session.city();
    const std::vector<std::uint32_t> road = block::gate_roads_of(*session.model.state.simulation)[1];
    const std::vector<std::uint8_t> cells = block::flow_cells_of(*session.model.state.simulation);
    Cell piece{};
    for (std::size_t step = road.size() / 3; step < road.size(); ++step) {
        const block::WallSpan street = block::choose_wall_span(block::CellGrid{cells, city.columns, city.rows}, city,
                                                               road[step] % city.columns, road[step] / city.columns);
        if (street.valid && street.cells.width * street.cells.height == 2) {
            piece = Cell{road[step] % city.columns, road[step] / city.columns};
            break;
        }
    }
    session.click(piece);
    REQUIRE(session.summary().walls == 1);
    session.press(HookKey::b, Cell{0, 0});
    session.press(HookKey::z, Cell{0, 0});
    std::uint32_t most = 0;
    for (std::uint32_t step = 0; step < 50; ++step) {
        session.run(60);
        const block::Summary summary = session.summary();
        most = std::max(most, summary.pressing);
        std::printf("tick=%llu pressing=%u walls=%u breaches=%llu walkers=%u\n",
                    static_cast<unsigned long long>(session.model.state.tick), summary.pressing, summary.walls,
                    static_cast<unsigned long long>(summary.breaches), summary.walkers);
        if (summary.pressing >= 4 || step == 49) {
            char name[48];
            std::snprintf(name, sizeof(name), "half_closed_%u", step);
            save_look(session, piece, 7.0F, nullptr, name);
            if (step > 30) {
                break;
            }
        }
    }
}

TEST_CASE("pictures of a horde that loses patience at a closed street", "[.look]") {
    using strata::samples_ui::BlockTool;
    Session session(false, 10, 192.0);
    const block::CityMap& city = session.city();
    const std::vector<std::uint32_t> road = block::gate_roads_of(*session.model.state.simulation)[1];
    const std::vector<std::uint8_t> cells = block::flow_cells_of(*session.model.state.simulation);
    Cell site{};
    session.use(BlockTool::brick_wall);
    for (std::size_t step = road.size() / 3; step < road.size(); ++step) {
        const block::WallSpan street = block::choose_wall_span(block::CellGrid{cells, city.columns, city.rows}, city,
                                                               road[step] % city.columns, road[step] / city.columns);
        if (!street.valid || street.occupied) {
            continue;
        }
        for (std::uint32_t y = street.cells.y; y < street.cells.y + street.cells.height; ++y) {
            for (std::uint32_t x = street.cells.x; x < street.cells.x + street.cells.width; ++x) {
                session.click(Cell{x, y});
            }
        }
        site = Cell{street.cells.x, street.cells.y};
        break;
    }
    REQUIRE(session.summary().walls >= 2);
    session.press(HookKey::b, Cell{0, 0});
    session.press(HookKey::z, Cell{0, 0});
    for (std::uint32_t step = 0; step < 60; ++step) {
        session.run(120);
        const block::Summary summary = session.summary();
        std::printf("tick=%llu pressing=%u walkers=%u walls=%u around=%u breaches=%llu\n",
                    static_cast<unsigned long long>(session.model.state.tick), summary.pressing, summary.walkers,
                    summary.walls, summary.going_around, static_cast<unsigned long long>(summary.breaches));
        if (step % 6 == 5) {
            char name[48];
            std::snprintf(name, sizeof(name), "patience_%02u", step);
            save_look(session, site, 5.0F, nullptr, name);
        }
    }
}

TEST_CASE("pictures of spawn points that open a yard among the buildings", "[.look]") {
    Session session(false, 10, 192.0);
    const block::CityMap& city = session.city();
    std::vector<Cell> sites;
    for (std::uint32_t y = 40; y < 80 && sites.size() < 2; y += 14) {
        for (std::uint32_t x = 40; x < 90 && sites.size() < 2; ++x) {
            if (block::preview_order(*session.model.state.simulation,
                                     block::PlayerCommand{block::CommandKind::place_spawn, x, y, 0, 0, 0})
                    .result == block::CommandResult::accepted) {
                sites.push_back(Cell{x, y});
                x += 20;
            }
        }
    }
    REQUIRE(sites.size() == 2);
    for (const Cell& site : sites) {
        session.order(block::PlayerCommand{block::CommandKind::place_spawn, site.x, site.y, 0, 0, 0});
    }
    session.run(1);
    REQUIRE(session.summary().spawn_points == 2);
    save_look(session, sites[0], 6.0F, nullptr, "spawn_yard_build");
    session.order(block::PlayerCommand{block::CommandKind::start_defence, 0, 0, 0, 0, 0});
    session.order(block::PlayerCommand{block::CommandKind::call_horde, 0, 0, 0, 0, 0});
    session.run(40);
    save_look(session, sites[0], 6.0F, nullptr, "spawn_yard_horde");
    static_cast<void>(city);
}

TEST_CASE("pictures of the units firing into the scripted hordes", "[.look]") {
    Session session(true, 10, 192.0);
    while (session.model.state.tick < 3300) {
        session.run(1);
    }
    std::uint32_t gunner_pictures = 0;
    std::uint32_t rocket_pictures = 0;
    for (std::uint32_t step = 0; step < 240 && (gunner_pictures < 3 || rocket_pictures < 6); ++step) {
        session.run(1);
        std::uint32_t index = 0;
        for (const block::UnitView& unit : block::units_of(*session.model.state.simulation)) {
            const block::UnitDefinition& definition = block::unit_definitions[unit.kind];
            const std::uint32_t elapsed = definition.cooldown_ticks - std::min(unit.cooldown, definition.cooldown_ticks);
            char name[64];
            if (unit.kind == block::gunner_kind && unit.cooldown + 1 == definition.cooldown_ticks &&
                gunner_pictures < 3) {
                std::snprintf(name, sizeof(name), "fire_gunner_%u", gunner_pictures++);
                save_look(session, Cell{unit.x, unit.y}, 7.0F, nullptr, name);
            }
            if (unit.kind == block::rocketeer_kind && unit.cooldown > 0 && rocket_pictures < 6 &&
                (elapsed == 20 || elapsed == 44 || elapsed == 58)) {
                std::snprintf(name, sizeof(name), "fire_rocket_%u_%u_at_%u", index, rocket_pictures++, elapsed);
                save_look(session, Cell{unit.x, unit.y}, 5.0F, nullptr, name);
            }
            ++index;
        }
    }
    CHECK(gunner_pictures + rocket_pictures > 0);
}
