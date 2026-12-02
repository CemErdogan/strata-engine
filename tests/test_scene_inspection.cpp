#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <string_view>

#include "strata/render/camera.h"
#include "strata/render/entity_picking.h"
#include "strata/sim/fixed_step_loop.h"
#include "scene_catalog_fixture.h"

namespace {

using strata::ecs::Entity;
using strata::sim::ComponentEdit;
using strata::sim::SceneState;

constexpr std::uint32_t entity_count = 1500;
constexpr std::uint64_t edit_tick = 40;
constexpr std::uint64_t total_ticks = 100;

const strata::sim::SceneDefinition& particles() {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("particles");
    REQUIRE(scene != nullptr);
    return *scene;
}

std::uint64_t float_bits(float value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(value));
    return bits;
}

struct EmitterField {
    strata::ecs::ComponentId component = 0;
    strata::ecs::FieldInfo field;
};

EmitterField find_emitter_field(const SceneState& state, std::string_view field_name) {
    for (const auto& reflection : state.simulation->reflection().all()) {
        if (reflection.name != "Emitter") {
            continue;
        }
        for (const auto& field : reflection.fields) {
            if (field.name == field_name) {
                return EmitterField{reflection.component, field};
            }
        }
    }
    FAIL("emitter field is not reflected");
    return {};
}

ComponentEdit launch_speed_edit(const SceneState& state, Entity entity, float value) {
    const EmitterField target = find_emitter_field(state, "launch_speed");
    return ComponentEdit{entity, target.component, target.field.offset, target.field.type, float_bits(value)};
}

std::uint64_t run_with_optional_edit(bool issue_edit, Entity entity = Entity{0, 0}, float value = 900.0F) {
    SceneState state;
    state.seed = 1;
    state.entity_count = entity_count;
    strata::sim::run_fixed_steps(particles(), state, edit_tick);
    if (issue_edit) {
        strata::sim::queue_component_edit(state, launch_speed_edit(state, entity, value));
    }
    strata::sim::run_fixed_steps(particles(), state, total_ticks - edit_tick);
    return *strata::sim::scene_state_hash(state);
}

}

TEST_CASE("an inspector edit changes the state hash deterministically") {
    const std::uint64_t edited_first = run_with_optional_edit(true);
    const std::uint64_t edited_second = run_with_optional_edit(true);
    const std::uint64_t untouched = run_with_optional_edit(false);
    CHECK(edited_first == edited_second);
    CHECK(edited_first != untouched);
    CHECK(run_with_optional_edit(true, Entity{0, 0}, 901.0F) != edited_first);
}

TEST_CASE("an edit is applied at the start of the next tick and not before") {
    SceneState state;
    state.seed = 1;
    state.entity_count = entity_count;
    strata::sim::run_fixed_steps(particles(), state, edit_tick);
    const std::uint64_t before = *strata::sim::scene_state_hash(state);
    const ComponentEdit edit = launch_speed_edit(state, Entity{0, 0}, 777.0F);
    strata::sim::queue_component_edit(state, edit);
    CHECK(*strata::sim::scene_state_hash(state) == before);
    REQUIRE(strata::sim::pending_edit_for(state, edit).has_value());
    strata::sim::run_fixed_steps(particles(), state, 1);
    CHECK_FALSE(strata::sim::pending_edit_for(state, edit).has_value());
    const EmitterField target = find_emitter_field(state, "launch_speed");
    const void* bytes = state.simulation->world().get_bytes(Entity{0, 0}, target.component);
    REQUIRE(bytes != nullptr);
    CHECK(strata::ecs::read_field_bits(bytes, target.field) == float_bits(777.0F));
}

TEST_CASE("an edit for an entity that no longer exists is dropped") {
    const std::uint64_t untouched = run_with_optional_edit(false);
    CHECK(run_with_optional_edit(true, Entity{0, 7}) == untouched);
    CHECK(run_with_optional_edit(true, Entity{4000000, 0}) == untouched);
}

TEST_CASE("repeated edits of one field keep only the latest value") {
    SceneState state;
    state.seed = 1;
    state.entity_count = entity_count;
    strata::sim::run_fixed_steps(particles(), state, edit_tick);
    strata::sim::queue_component_edit(state, launch_speed_edit(state, Entity{0, 0}, 500.0F));
    strata::sim::queue_component_edit(state, launch_speed_edit(state, Entity{0, 0}, 900.0F));
    CHECK(state.pending_input.edits.size() == 1);
    strata::sim::run_fixed_steps(particles(), state, total_ticks - edit_tick);
    CHECK(*strata::sim::scene_state_hash(state) == run_with_optional_edit(true));
}

TEST_CASE("default scene parameters reproduce the parameterless run exactly") {
    SceneState plain;
    plain.seed = 1;
    plain.entity_count = entity_count;
    SceneState explicit_defaults;
    explicit_defaults.seed = 1;
    explicit_defaults.entity_count = entity_count;
    explicit_defaults.parameters = strata::sim::default_parameter_values(particles());
    strata::sim::run_fixed_steps(particles(), plain, 120);
    strata::sim::run_fixed_steps(particles(), explicit_defaults, 120);
    CHECK(*strata::sim::scene_state_hash(plain) == *strata::sim::scene_state_hash(explicit_defaults));
    SceneState changed;
    changed.seed = 1;
    changed.entity_count = entity_count;
    changed.parameters = strata::sim::default_parameter_values(particles());
    changed.parameters[0] = 900.0;
    strata::sim::run_fixed_steps(particles(), changed, 120);
    CHECK(*strata::sim::scene_state_hash(plain) != *strata::sim::scene_state_hash(changed));
}

TEST_CASE("the particles draw list lists every particle and emitter with its entity") {
    SceneState state;
    state.seed = 1;
    state.entity_count = entity_count;
    strata::sim::run_fixed_steps(particles(), state, 30);
    strata::sim::DrawList list;
    strata::sim::collect_scene_draw_list(particles(), state, list);
    CHECK(list.items.size() == *strata::sim::scene_entity_count(state));
    for (const auto& item : list.items) {
        CHECK(state.simulation->world().alive(item.entity));
    }
    std::size_t rectangles = 0;
    for (const auto& item : list.items) {
        rectangles += item.shape == strata::sim::ShapeKind::rectangle ? 1U : 0U;
    }
    CHECK(rectangles == 4);
}

TEST_CASE("picking returns the nearest entity under the cursor with the drawing camera") {
    using strata::render::Camera;
    using strata::render::Point2;
    strata::sim::DrawList list;
    list.items.push_back({100.0F, 100.0F, 3.0F, {}, strata::sim::ShapeKind::circle, Entity{5, 0}});
    list.items.push_back({104.0F, 100.0F, 3.0F, {}, strata::sim::ShapeKind::circle, Entity{2, 0}});
    list.items.push_back({400.0F, 300.0F, 8.0F, {}, strata::sim::ShapeKind::rectangle, Entity{9, 0}});
    const Camera camera{200.0F, 150.0F, 2.0F};
    constexpr unsigned width = 800;
    constexpr unsigned height = 600;
    const Point2 first = strata::render::world_to_pixel(camera, Point2{100.0F, 100.0F}, width, height);
    const auto near_first = strata::render::pick_nearest(list, camera, Point2{first.x + 1.0F, first.y}, width, height);
    REQUIRE(near_first.has_value());
    CHECK(near_first->index == 5);
    const Point2 second = strata::render::world_to_pixel(camera, Point2{104.0F, 100.0F}, width, height);
    const auto near_second = strata::render::pick_nearest(list, camera, Point2{second.x, second.y + 1.0F}, width, height);
    REQUIRE(near_second.has_value());
    CHECK(near_second->index == 2);
    const Point2 box = strata::render::world_to_pixel(camera, Point2{400.0F, 300.0F}, width, height);
    const auto on_box = strata::render::pick_nearest(list, camera, Point2{box.x + 10.0F, box.y - 10.0F}, width, height);
    REQUIRE(on_box.has_value());
    CHECK(on_box->index == 9);
    CHECK_FALSE(strata::render::pick_nearest(list, camera, Point2{5.0F, 5.0F}, width, height).has_value());
    const Point2 world = strata::render::pixel_to_world(camera, first, width, height);
    CHECK(world.x == 100.0F);
    CHECK(world.y == 100.0F);
}
