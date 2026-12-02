#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "strata/sim/fixed_step_loop.h"
#include "scene_catalog_fixture.h"

namespace {

std::vector<std::uint64_t> hash_stream(std::uint64_t seed, std::uint32_t entities, int ticks) {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("particles");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    state.seed = seed;
    state.entity_count = entities;
    std::vector<std::uint64_t> hashes;
    for (int tick = 0; tick < ticks; ++tick) {
        strata::sim::run_fixed_steps(*scene, state, 1);
        hashes.push_back(*strata::sim::scene_state_hash(state));
    }
    return hashes;
}

}

TEST_CASE("the particles scene produces the same hash stream for the same seed") {
    const auto first = hash_stream(3, 2000, 240);
    const auto second = hash_stream(3, 2000, 240);
    CHECK(first == second);
    CHECK(first != hash_stream(4, 2000, 240));
}

TEST_CASE("the particles scene keeps its population and exercises structural churn") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("particles");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    state.seed = 1;
    state.entity_count = 3000;
    strata::sim::run_fixed_steps(*scene, state, 600);
    const auto count = strata::sim::scene_entity_count(state);
    REQUIRE(count.has_value());
    CHECK(*count > 2400);
    CHECK(*count < 3600);
    const strata::ecs::World& world = state.simulation->world();
    std::size_t populated_archetypes = 0;
    for (const auto& stats : world.all_archetype_stats()) {
        populated_archetypes += stats.entity_count > 0 ? 1U : 0U;
    }
    CHECK(populated_archetypes >= 3);
    CHECK(world.tick() == 600);
}

TEST_CASE("the blank scene has an empty world with a state hash") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("blank");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    CHECK_FALSE(strata::sim::scene_state_hash(state).has_value());
    strata::sim::run_fixed_steps(*scene, state, 1);
    CHECK(strata::sim::scene_entity_count(state) == std::size_t{0});
    CHECK(strata::sim::scene_state_hash(state).has_value());
}

TEST_CASE("the particles schedule has the documented stage layout") {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find("particles");
    REQUIRE(scene != nullptr);
    strata::sim::SceneState state;
    state.seed = 1;
    strata::sim::ensure_simulation(*scene, state);
    const strata::ecs::Scheduler& scheduler = state.simulation->scheduler();
    REQUIRE(scheduler.system_count() == 7);
    CHECK(scheduler.system(0).name == "spawn");
    CHECK(scheduler.system(6).name == "fade");
    CHECK(scheduler.layout().stage_of_system == std::vector<std::uint32_t>{0, 0, 1, 2, 3, 4, 5});
}
