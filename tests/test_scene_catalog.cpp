#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <iterator>
#include <span>
#include <string_view>

#include "scene_catalog_fixture.h"
#include "strata/samples/scenes.h"
#include "strata/sim/recording.h"
#include "strata/sim/scene_run.h"

namespace {

void setup_probe(strata::sim::SceneSimulation&) {}

const strata::sim::SceneDefinition probe_scene{"catalog_probe", strata::sim::Color8{3, 4, 5, 255}, 0, &setup_probe};

}

TEST_CASE("built-in scenes keep their indices when sample scenes are appended") {
    const strata::sim::SceneCatalog& builtin = strata::tests::builtin_catalog();
    strata::sim::SceneCatalog combined(strata::sim::builtin_scenes());
    combined.append(strata::samples::scenes());
    REQUIRE(combined.size() == builtin.size() + strata::samples::scenes().size());
    constexpr std::string_view expected[] = {"blank", "particles", "swarm", "rubble", "arena"};
    for (std::size_t index = 0; index < std::size(expected); ++index) {
        CHECK(builtin[index].name == expected[index]);
        CHECK(combined[index].name == expected[index]);
        CHECK(combined.index_of(expected[index]) == index);
    }
    CHECK(combined.index_of("swarm-garden") == std::size(expected));
    CHECK_FALSE(builtin.find("swarm-garden") != nullptr);
}

TEST_CASE("a scene appended to the catalog is found, indexed after the built-ins and simulated") {
    strata::sim::SceneCatalog catalog(strata::sim::builtin_scenes());
    const std::size_t builtin_count = catalog.size();
    CHECK(catalog.find("catalog_probe") == nullptr);
    catalog.append(std::span<const strata::sim::SceneDefinition>(&probe_scene, 1));
    REQUIRE(catalog.size() == builtin_count + 1);
    const strata::sim::SceneDefinition* found = catalog.find("catalog_probe");
    REQUIRE(found != nullptr);
    CHECK(catalog.index_of("catalog_probe") == builtin_count);
    CHECK(catalog.index_of(found) == builtin_count);
    CHECK(&catalog[builtin_count] == found);
    CHECK(catalog.find("no_such_scene") == nullptr);
    CHECK_FALSE(catalog.index_of("no_such_scene").has_value());

    strata::sim::SceneRunSpec spec;
    spec.scene = found;
    spec.seed = 3;
    const auto first = strata::sim::run_hash_stream(spec, 5, nullptr);
    const auto second = strata::sim::run_hash_stream(spec, 5, nullptr);
    CHECK(first.size() == 6);
    CHECK(first == second);
}

TEST_CASE("a recording of an appended scene replays only against a catalog that contains it") {
    strata::sim::SceneCatalog catalog(strata::sim::builtin_scenes());
    catalog.append(std::span<const strata::sim::SceneDefinition>(&probe_scene, 1));
    strata::sim::SceneRunSpec spec;
    spec.scene = catalog.find("catalog_probe");
    REQUIRE(spec.scene != nullptr);
    spec.seed = 9;
    const strata::sim::Recording recording = strata::sim::record_scene(spec, 8, nullptr);
    const auto replayed = strata::sim::replay_recording(catalog, recording, nullptr);
    REQUIRE(replayed.has_value());
    CHECK_FALSE(replayed->divergence.has_value());
    CHECK_FALSE(strata::sim::replay_recording(strata::tests::builtin_catalog(), recording, nullptr).has_value());
}
