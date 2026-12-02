#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <vector>

#include "strata/ecs/read_view.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/fixed_step_loop.h"
#include "scene_catalog_fixture.h"
#include "strata/sim/strata_workloads.h"
#include "strata/sim/swarm_scene.h"
#include "strata/sim/workload_components.h"

namespace {

using strata::sim::LogicalPosition;

const strata::sim::SceneDefinition& swarm() {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("swarm");
    REQUIRE(scene != nullptr);
    return *scene;
}

std::vector<LogicalPosition> swarm_positions(const strata::sim::SceneState& state) {
    const strata::ecs::World& world = state.simulation->world();
    std::vector<LogicalPosition> out;
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const strata::ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto positions = strata::ecs::read_column<strata::sim::workloads::Position>(world, archetype, chunk);
            const auto ids = strata::ecs::read_column<strata::sim::workloads::LogicalId>(world, archetype, chunk);
            for (std::size_t row = 0; row < positions.size(); ++row) {
                out.push_back(LogicalPosition{ids[row].value, positions[row].x, positions[row].y});
            }
        }
    }
    std::sort(out.begin(), out.end(),
              [](const LogicalPosition& left, const LogicalPosition& right) { return left.logical_id < right.logical_id; });
    return out;
}

}

TEST_CASE("the swarm scene with the W1 settings reproduces the W1 workload bit for bit") {
    constexpr std::uint32_t entities = 3000;
    constexpr int ticks = 30;
    strata::sim::SceneState state;
    state.seed = 7;
    state.entity_count = entities;
    state.parameters = {0.08, 0.02, 20.0, 10.0, 40.0};
    strata::sim::run_fixed_steps(swarm(), state, ticks);

    strata::sim::WorkloadConfig config;
    config.seed = 7;
    config.entity_count = entities;
    auto workload = strata::sim::make_strata_workload(strata::sim::WorkloadId::w1_flocking, config);
    for (int tick = 0; tick < ticks; ++tick) {
        workload->step();
    }
    std::vector<LogicalPosition> expected;
    workload->export_positions(expected);
    const std::vector<LogicalPosition> actual = swarm_positions(state);
    REQUIRE(actual.size() == expected.size());
    for (std::size_t index = 0; index < actual.size(); ++index) {
        INFO("logical id " << expected[index].logical_id);
        CHECK(actual[index].logical_id == expected[index].logical_id);
        CHECK(std::bit_cast<std::uint32_t>(actual[index].x) == std::bit_cast<std::uint32_t>(expected[index].x));
        CHECK(std::bit_cast<std::uint32_t>(actual[index].y) == std::bit_cast<std::uint32_t>(expected[index].y));
    }
}

TEST_CASE("explicit swarm defaults reproduce the parameterless run") {
    strata::sim::SceneState implicit;
    implicit.seed = 3;
    implicit.entity_count = 1200;
    strata::sim::run_fixed_steps(swarm(), implicit, 20);
    strata::sim::SceneState explicit_defaults;
    explicit_defaults.seed = 3;
    explicit_defaults.entity_count = 1200;
    explicit_defaults.parameters = strata::sim::default_parameter_values(swarm());
    strata::sim::run_fixed_steps(swarm(), explicit_defaults, 20);
    CHECK(strata::sim::scene_state_hash(implicit) == strata::sim::scene_state_hash(explicit_defaults));
}

TEST_CASE("the swarm scene draws every boid, sizes its extent from the entity count and keeps the W1 schedule") {
    strata::sim::SceneState state;
    state.seed = 1;
    state.entity_count = 2500;
    CHECK(strata::sim::scene_extent(swarm(), state).width == strata::sim::swarm_default_extent.width);
    strata::sim::run_fixed_steps(swarm(), state, 3);
    strata::sim::DrawList list;
    strata::sim::collect_scene_draw_list(swarm(), state, list);
    REQUIRE(list.items.size() == 2500);
    std::vector<std::uint32_t> indices;
    for (const strata::sim::DrawItem& item : list.items) {
        CHECK(state.simulation->world().alive(item.entity));
        indices.push_back(item.entity.index);
    }
    std::sort(indices.begin(), indices.end());
    CHECK(std::adjacent_find(indices.begin(), indices.end()) == indices.end());
    const strata::sim::WorldExtent extent = strata::sim::scene_extent(swarm(), state);
    CHECK(extent.width == 500.0F);
    CHECK(extent.height == 500.0F);
    CHECK(swarm().default_entity_count == strata::sim::swarm_default_entity_count);

    const strata::ecs::Scheduler& scheduler = state.simulation->scheduler();
    REQUIRE(scheduler.system_count() == 3);
    CHECK(scheduler.system(0).name == "grid_build");
    CHECK(scheduler.system(1).name == "steer");
    CHECK(scheduler.system(2).name == "integrate");
    CHECK(scheduler.layout().stage_of_system == std::vector<std::uint32_t>{0, 1, 2});
}
