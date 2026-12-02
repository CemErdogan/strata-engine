#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "benchmark_runner_panel.h"
#include "physics_debug_model.h"
#include "strata/render/debug_overlay.h"
#include "strata/render/scene_renderer.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/physics_debug.h"
#include "scene_catalog_fixture.h"

namespace {

using strata::studio::PhysicsDebugToggles;
using strata::studio::PhysicsDebugView;

constexpr std::uint32_t small_body_count = 240;
constexpr std::uint64_t settle_ticks = 90;

const PhysicsDebugToggles all_on{true, true, true, true};

void start_rubble(strata::sim::SceneState& state, const strata::sim::SceneDefinition& scene) {
    state.seed = 1;
    state.entity_count = small_body_count;
    state.parameters = strata::sim::default_parameter_values(scene);
    strata::sim::ensure_simulation(scene, state);
}

}

TEST_CASE("the physics debug counts agree with the engine debug views on a small rubble world") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("rubble");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    start_rubble(state, *scene);
    strata::sim::run_fixed_steps(*scene, state, settle_ticks);

    PhysicsDebugView view;
    strata::studio::build_physics_debug_view(state, all_on, view);
    REQUIRE(view.counts.available);

    const strata::sim::physics::PhysicsFrame* frame = strata::sim::scene_physics_frame(*state.simulation);
    REQUIRE(frame != nullptr);
    std::vector<strata::sim::BodyBoundsView> bounds;
    std::vector<strata::sim::BodyVelocityView> velocities;
    std::vector<strata::sim::GridCellView> cells;
    std::vector<strata::sim::ContactView> contacts;
    strata::sim::collect_body_bounds(state.simulation->world(), bounds);
    strata::sim::collect_body_velocities(state.simulation->world(), velocities);
    strata::sim::collect_occupied_grid_cells(*frame, cells);
    strata::sim::collect_contacts(*frame, contacts);

    CHECK(view.counts.body_count == bounds.size());
    CHECK(view.counts.body_count == frame->body_count());
    CHECK(view.counts.dynamic_body_count == velocities.size());
    CHECK(view.counts.body_count == small_body_count + 3);
    CHECK(view.counts.contact_count == contacts.size());
    CHECK(view.counts.occupied_cells == cells.size());
    CHECK(view.counts.contact_count > 0);
    CHECK(view.counts.occupied_cells > 0);

    std::size_t moving = 0;
    for (const strata::sim::BodyVelocityView& body : velocities) {
        if (body.velocity.x * body.velocity.x + body.velocity.y * body.velocity.y >= 0.05F * 0.05F) {
            ++moving;
        }
    }
    const std::size_t expected_lines = cells.size() * 4 + bounds.size() * 4 + contacts.size() * 3 + moving;
    CHECK(view.overlay.lines.size() == expected_lines);
}

TEST_CASE("each toggle adds only its own primitives to the overlay") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("rubble");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    start_rubble(state, *scene);
    strata::sim::run_fixed_steps(*scene, state, settle_ticks);

    PhysicsDebugView none;
    strata::studio::build_physics_debug_view(state, PhysicsDebugToggles{}, none);
    CHECK(none.overlay.empty());
    CHECK(none.counts.available);

    const PhysicsDebugToggles singles[] = {{true, false, false, false},
                                           {false, true, false, false},
                                           {false, false, true, false},
                                           {false, false, false, true}};
    std::size_t sum = 0;
    for (const PhysicsDebugToggles& toggles : singles) {
        PhysicsDebugView view;
        strata::studio::build_physics_debug_view(state, toggles, view);
        CHECK_FALSE(view.overlay.empty());
        sum += view.overlay.lines.size();
    }
    PhysicsDebugView everything;
    strata::studio::build_physics_debug_view(state, all_on, everything);
    CHECK(everything.overlay.lines.size() == sum);
}

TEST_CASE("a scene without physics reports no physics frame and draws nothing") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("particles");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    state.seed = 1;
    state.entity_count = 200;
    state.parameters = strata::sim::default_parameter_values(*scene);
    strata::sim::ensure_simulation(*scene, state);
    strata::sim::run_fixed_steps(*scene, state, 10);
    PhysicsDebugView view;
    strata::studio::build_physics_debug_view(state, all_on, view);
    CHECK_FALSE(view.counts.available);
    CHECK(view.overlay.empty());

    strata::sim::SceneState empty;
    strata::studio::build_physics_debug_view(empty, all_on, view);
    CHECK_FALSE(view.counts.available);
}

TEST_CASE("building the overlay every tick does not change the hash stream") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("rubble");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState plain;
    strata::sim::SceneState observed;
    start_rubble(plain, *scene);
    start_rubble(observed, *scene);
    PhysicsDebugView view;
    for (std::uint64_t tick = 0; tick < 120; ++tick) {
        strata::sim::run_fixed_steps(*scene, plain, 1);
        strata::sim::run_fixed_steps(*scene, observed, 1);
        strata::studio::build_physics_debug_view(observed, all_on, view);
        const auto plain_hash = strata::sim::scene_state_hash(plain);
        const auto observed_hash = strata::sim::scene_state_hash(observed);
        REQUIRE(plain_hash.has_value());
        REQUIRE(observed_hash.has_value());
        REQUIRE(*plain_hash == *observed_hash);
    }
}

TEST_CASE("the overlay becomes thin quads in target pixels") {
    strata::render::DebugOverlay overlay;
    overlay.add_line({0.0F, 0.0F}, {10.0F, 0.0F}, {1, 2, 3, 4});
    overlay.add_rectangle({0.0F, 0.0F}, {2.0F, 2.0F}, {5, 6, 7, 8});
    overlay.add_cross({1.0F, 1.0F}, 0.5F, {9, 10, 11, 12});
    overlay.add_arrow({0.0F, 0.0F}, {10.0F, 0.0F}, {13, 14, 15, 16});
    CHECK(overlay.lines.size() == 1 + 4 + 2 + 1);

    strata::render::Camera camera;
    camera.center_x = 0.0F;
    camera.center_y = 0.0F;
    camera.scale = 4.0F;
    const strata::render::Atlas atlas;
    strata::render::SpriteBatch batch;
    strata::render::append_overlay_geometry(overlay, atlas, camera, 200, 100, batch);
    const auto& vertices = batch.bucket(strata::render::TextureId::atlas, strata::render::Layer::overlay);
    REQUIRE(vertices.size() == (overlay.lines.size() + 1) * 6);
    float lowest_x = vertices[0].x;
    float highest_x = vertices[0].x;
    for (std::size_t index = 0; index < 6; ++index) {
        CHECK(vertices[index].color == strata::render::Rgba{1, 2, 3, 4});
        lowest_x = std::min(lowest_x, vertices[index].x);
        highest_x = std::max(highest_x, vertices[index].x);
    }
    CHECK(lowest_x == 100.0F);
    CHECK(highest_x == 140.0F);
    CHECK(batch.draw_call_count() == 1);

    strata::sim::DrawList list;
    strata::render::SceneRenderer renderer;
    strata::render::SceneDrawOptions options;
    renderer.build(list, camera, 200, 100, options);
    CHECK(renderer.batch().empty());
    options.overlay = &overlay;
    renderer.build(list, camera, 200, 100, options);
    CHECK(renderer.batch().bucket(strata::render::TextureId::atlas, strata::render::Layer::overlay).size() ==
          (overlay.lines.size() + 1) * 6);
}

TEST_CASE("the benchmark runner offers every workload including the rigid-body pile") {
    const auto choices = strata::studio::benchmark_workload_choices();
    std::vector<strata::sim::WorkloadId> found(choices.begin(), choices.end());
    CHECK(found.size() == 4);
    const auto has = [&](strata::sim::WorkloadId id) {
        for (const strata::sim::WorkloadId candidate : found) {
            if (candidate == id) {
                return true;
            }
        }
        return false;
    };
    CHECK(has(strata::sim::WorkloadId::w1_flocking));
    CHECK(has(strata::sim::WorkloadId::w2_particles));
    CHECK(has(strata::sim::WorkloadId::w3_pile));
    CHECK(has(strata::sim::WorkloadId::w4_churn));
}
