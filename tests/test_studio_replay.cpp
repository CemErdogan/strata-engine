#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <bit>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "editor_model.h"
#include "snapshot_model.h"
#include "strata/core/log_buffer.h"
#include "scene_catalog_fixture.h"
#include "strata/sim/scene_run.h"

namespace {

using strata::studio::EditorModel;

constexpr std::uint32_t test_entities = 300;
constexpr std::uint64_t test_seed = 1;

std::size_t swarm_index() {
    const auto scenes = strata::tests::builtin_catalog().scenes();
    for (std::size_t index = 0; index < scenes.size(); ++index) {
        if (scenes[index].name == "swarm") {
            return index;
        }
    }
    FAIL("the swarm scene is not registered");
    return 0;
}

struct Fixture {
    strata::core::LogBuffer log;
    EditorModel model{log, strata::tests::builtin_catalog()};

    Fixture() {
        model.measure_ticks = false;
        model.playing = false;
        model.threads = 1;
    }

    void start(bool history, std::uint32_t capacity = strata::studio::default_history_capacity) {
        model.history.capacity = capacity;
        model.history.enabled = history;
        const std::size_t index = swarm_index();
        strata::studio::start_scene(model, index, test_seed, test_entities,
                                    strata::sim::default_parameter_values(strata::tests::builtin_catalog().scenes()[index]));
    }

    std::uint64_t hash() const { return strata::sim::scene_state_hash(model.state).value(); }

    void step(std::uint64_t ticks) {
        for (std::uint64_t tick = 0; tick < ticks; ++tick) {
            strata::studio::step_tick(model);
            strata::studio::service_monitor(model);
        }
    }

    std::vector<std::uint64_t> run_recorded(std::uint64_t ticks) {
        std::vector<std::uint64_t> hashes;
        strata::sim::ensure_simulation(strata::studio::current_scene(model), model.state);
        strata::studio::service_monitor(model);
        hashes.push_back(hash());
        for (std::uint64_t tick = 0; tick < ticks; ++tick) {
            step(1);
            hashes.push_back(hash());
        }
        return hashes;
    }
};

std::vector<std::uint64_t> reference_stream(std::uint64_t ticks) {
    strata::sim::SceneRunSpec spec;
    spec.scene = strata::tests::builtin_catalog().find("swarm");
    spec.seed = test_seed;
    spec.entity_count = test_entities;
    spec.parameters = strata::sim::default_parameter_values(*spec.scene);
    return strata::sim::run_hash_stream(spec, ticks, nullptr);
}

std::filesystem::path scratch_file(const std::string& name) {
    return std::filesystem::temp_directory_path() / ("strata_replay_" + std::to_string(::getpid()) + "_" + name);
}

}

TEST_CASE("a rewind of eight ticks followed by resimulation reaches the original hash") {
    Fixture fixture;
    fixture.start(true);
    const std::vector<std::uint64_t> stream = fixture.run_recorded(30);
    REQUIRE(fixture.model.state.tick == 30);

    REQUIRE(strata::studio::rewind_to_tick(fixture.model, 22));
    CHECK(fixture.model.state.tick == 22);
    CHECK(fixture.hash() == stream[22]);
    fixture.step(8);
    CHECK(fixture.model.state.tick == 30);
    CHECK(fixture.hash() == stream[30]);

    REQUIRE(strata::studio::scrub_to_tick(fixture.model, 22));
    CHECK(fixture.hash() == stream[22]);
    CHECK(strata::studio::build_replay_view(fixture.model.state, fixture.model.replay, fixture.model.history).can_step_forward);
    REQUIRE(strata::studio::jump_to_tick(fixture.model, 30));
    CHECK(fixture.hash() == stream[30]);
    CHECK_FALSE(strata::studio::jump_to_tick(fixture.model, 31));
}

TEST_CASE("rewinding outside the ring fails and leaves the world alone") {
    Fixture fixture;
    fixture.start(true, 16);
    const std::vector<std::uint64_t> stream = fixture.run_recorded(40);
    const auto view = strata::studio::build_replay_view(fixture.model.state, fixture.model.replay, fixture.model.history);
    REQUIRE(view.ring_oldest.has_value());
    CHECK(*view.ring_oldest == 25);
    CHECK(view.occupancy == 16);
    CHECK_FALSE(strata::studio::rewind_to_tick(fixture.model, 10));
    CHECK(fixture.model.state.tick == 40);
    CHECK(fixture.hash() == stream[40]);
    CHECK(strata::studio::rewind_to_tick(fixture.model, 25));
    CHECK(fixture.hash() == stream[25]);
}

TEST_CASE("history on, a shadow world, a mode toggle and rewinds never change the live hash stream", "[cross_thread]") {
    const std::vector<std::uint64_t> reference = reference_stream(60);
    Fixture fixture;
    fixture.start(true);
    strata::studio::enable_monitor(fixture.model, 4);
    strata::sim::ensure_simulation(strata::studio::current_scene(fixture.model), fixture.model.state);
    strata::studio::service_monitor(fixture.model);
    const auto check_here = [&] { CHECK(fixture.hash() == reference[fixture.model.state.tick]); };
    check_here();
    for (int tick = 0; tick < 20; ++tick) {
        fixture.step(1);
        check_here();
    }
    strata::studio::set_history_mode(fixture.model, strata::ecs::SnapshotMode::full);
    fixture.step(10);
    check_here();
    REQUIRE(strata::studio::rewind_to_tick(fixture.model, 25));
    check_here();
    REQUIRE(strata::studio::jump_to_tick(fixture.model, 30));
    check_here();
    fixture.step(30);
    check_here();
    CHECK(fixture.model.state.tick == 60);
    CHECK_FALSE(fixture.model.monitor.first_divergence().has_value());
}

TEST_CASE("the monitor reports a match for one against eight threads over 120 ticks", "[cross_thread]") {
    Fixture fixture;
    fixture.start(false);
    strata::studio::enable_monitor(fixture.model, 8);
    fixture.run_recorded(120);
    const strata::studio::DeterminismMonitor& monitor = fixture.model.monitor;
    CHECK(monitor.threads() == 8);
    CHECK(monitor.shadow_tick() == 120);
    CHECK(monitor.compared_ticks() == 121);
    CHECK(monitor.matching_ticks() == 121);
    CHECK_FALSE(monitor.first_divergence().has_value());
    CHECK(monitor.shadow_hash().value() == fixture.hash());
    REQUIRE_FALSE(monitor.entries().empty());
    CHECK(monitor.entries().back().tick == 120);
    CHECK(monitor.entries().size() == strata::studio::monitor_history_capacity);
}

TEST_CASE("the shadow world receives the same edits as the live world", "[cross_thread]") {
    Fixture fixture;
    fixture.start(false);
    strata::studio::enable_monitor(fixture.model, 2);
    fixture.run_recorded(10);
    const strata::sim::SceneSimulation& simulation = *fixture.model.state.simulation;
    const strata::ecs::Entity entity = strata::studio::lowest_live_entity(fixture.model);
    std::optional<strata::sim::ComponentEdit> edit;
    for (strata::ecs::ComponentId id = 0; id < simulation.world().components().count() && !edit; ++id) {
        const strata::ecs::ComponentReflection* reflection = simulation.reflection().find(id);
        if (reflection == nullptr || !simulation.world().has_id(entity, id)) {
            continue;
        }
        for (const strata::ecs::FieldInfo& field : reflection->fields) {
            if (field.type == strata::ecs::FieldType::f32) {
                edit = strata::sim::ComponentEdit{entity, id, field.offset, field.type,
                                                  std::bit_cast<std::uint32_t>(123.0F)};
                break;
            }
        }
    }
    REQUIRE(edit.has_value());
    const std::uint64_t unedited = fixture.hash();
    strata::sim::queue_component_edit(fixture.model.state, *edit);
    fixture.step(5);
    CHECK(fixture.model.replay.input_log.size() == 1);
    CHECK(fixture.model.replay.input_log.front().tick == 10);
    CHECK_FALSE(fixture.model.monitor.first_divergence().has_value());
    CHECK(fixture.model.monitor.shadow_hash().value() == fixture.hash());
    CHECK(fixture.hash() != unedited);
}

bool corrupt_shadow_world(strata::studio::DeterminismMonitor& monitor) {
    strata::ecs::World& world = monitor.shadow_state().simulation->world();
    const auto records = world.entity_table().records();
    for (std::uint32_t index = 0; index < records.size(); ++index) {
        if (records[index].archetype == strata::ecs::dead_archetype) {
            continue;
        }
        const strata::ecs::Entity entity{index, records[index].generation};
        for (strata::ecs::ComponentId id = 0; id < world.components().count(); ++id) {
            if (world.has_id(entity, id) && world.components().info(id).size > 0) {
                static_cast<std::uint8_t*>(world.get_bytes_mut(entity, id))[0] ^= 0x5A;
                return true;
            }
        }
    }
    return false;
}

TEST_CASE("a corrupted shadow world is reported at the first diverging tick", "[cross_thread]") {
    Fixture fixture;
    fixture.start(false);
    strata::studio::enable_monitor(fixture.model, 8);
    fixture.run_recorded(50);
    strata::studio::DeterminismMonitor& monitor = fixture.model.monitor;
    REQUIRE_FALSE(monitor.first_divergence().has_value());
    REQUIRE(corrupt_shadow_world(monitor));
    fixture.step(10);
    REQUIRE(monitor.first_divergence().has_value());
    CHECK(monitor.first_divergence()->tick == 51);
    CHECK(monitor.first_divergence()->live != monitor.first_divergence()->shadow);
    CHECK(monitor.matching_ticks() == 51);
    CHECK(monitor.compared_ticks() == 61);
    CHECK(monitor.entries().back().tick == 60);
    CHECK_FALSE(monitor.entries().back().match());
}

TEST_CASE("a rewind before the first diverging tick clears the latch and the shadow converges again", "[cross_thread]") {
    Fixture fixture;
    fixture.start(true);
    strata::studio::enable_monitor(fixture.model, 8);
    fixture.run_recorded(50);
    strata::studio::DeterminismMonitor& monitor = fixture.model.monitor;
    REQUIRE(corrupt_shadow_world(monitor));
    fixture.step(10);
    REQUIRE(monitor.first_divergence().has_value());
    REQUIRE(strata::studio::rewind_to_tick(fixture.model, 45));
    CHECK(monitor.shadow_tick() == 45);
    CHECK_FALSE(monitor.first_divergence().has_value());
    CHECK(monitor.shadow_hash().value() == fixture.hash());
    fixture.step(15);
    CHECK_FALSE(monitor.first_divergence().has_value());
    CHECK(monitor.shadow_hash().value() == fixture.hash());
    CHECK(monitor.matching_ticks() == monitor.compared_ticks());
}

TEST_CASE("a live rewind keeps the shadow world on the same tick, restoring or rebuilding it", "[cross_thread]") {
    Fixture fixture;
    fixture.start(true, 16);
    strata::studio::enable_monitor(fixture.model, 2);
    const std::vector<std::uint64_t> stream = fixture.run_recorded(40);
    REQUIRE(strata::studio::rewind_to_tick(fixture.model, 30));
    strata::studio::service_monitor(fixture.model);
    CHECK(fixture.model.monitor.shadow_tick() == 30);
    CHECK(fixture.model.monitor.shadow_hash().value() == stream[30]);

    REQUIRE(strata::studio::jump_to_tick(fixture.model, 40));
    strata::studio::service_monitor(fixture.model);
    CHECK(fixture.model.monitor.shadow_tick() == 40);

    strata::studio::DeterminismMonitor& monitor = fixture.model.monitor;
    monitor.rewind(5);
    CHECK_FALSE(monitor.has_shadow());
    for (int round = 0; round < 3 && monitor.shadow_tick() < 40; ++round) {
        strata::studio::service_monitor(fixture.model);
    }
    CHECK(monitor.shadow_tick() == 40);
    CHECK(monitor.shadow_hash().value() == stream[40]);
}

TEST_CASE("the snapshot view agrees with the ring it reads") {
    Fixture fixture;
    fixture.start(true, 16);
    fixture.run_recorded(30);
    const strata::ecs::SnapshotRing* ring = fixture.model.state.simulation->snapshot_ring();
    REQUIRE(ring != nullptr);
    const strata::studio::SnapshotView view = strata::studio::build_snapshot_view(ring);
    CHECK(view.enabled);
    CHECK(view.mode == ring->mode());
    CHECK(view.capacity == ring->capacity());
    CHECK(view.occupancy == ring->occupancy());
    REQUIRE(view.rows.size() == ring->occupancy());
    std::uint64_t copied_columns = 0;
    std::uint64_t referenced_columns = 0;
    std::uint64_t copied_bytes = 0;
    std::uint64_t referenced_bytes = 0;
    double ratio_sum = 0.0;
    for (std::uint32_t age = 0; age < ring->occupancy(); ++age) {
        const strata::ecs::SnapshotSlotStats& stats = ring->slot_stats(age);
        CHECK(view.rows[age].stats.tick == stats.tick);
        copied_columns += stats.copied_columns;
        referenced_columns += stats.referenced_columns;
        copied_bytes += stats.copied_bytes();
        referenced_bytes += stats.referenced_bytes();
        ratio_sum += stats.dirty_chunk_ratio();
    }
    CHECK(view.copied_columns == copied_columns);
    CHECK(view.referenced_columns == referenced_columns);
    CHECK(view.copied_bytes == copied_bytes);
    CHECK(view.referenced_bytes == referenced_bytes);
    CHECK(view.mean_dirty_ratio == ratio_sum / static_cast<double>(ring->occupancy()));
    CHECK(view.pool.live_blocks == ring->pool_stats().live_blocks);
    CHECK(view.pool.reserved_bytes == ring->pool_stats().reserved_bytes);
    CHECK(view.rows.front().stats.tick == *ring->oldest_tick());
    CHECK(view.rows.back().stats.tick == *ring->newest_tick());

    CHECK_FALSE(strata::studio::build_snapshot_view(nullptr).enabled);
}

TEST_CASE("toggling the snapshot mode starts a new ring in the other mode") {
    Fixture fixture;
    fixture.start(true, 16);
    fixture.run_recorded(10);
    strata::studio::set_history_mode(fixture.model, strata::ecs::SnapshotMode::full);
    const strata::ecs::SnapshotRing* ring = fixture.model.state.simulation->snapshot_ring();
    REQUIRE(ring != nullptr);
    CHECK(ring->mode() == strata::ecs::SnapshotMode::full);
    CHECK(ring->occupancy() == 1);
    CHECK(*ring->newest_tick() == 10);
    fixture.step(3);
    const strata::studio::SnapshotView view = strata::studio::build_snapshot_view(ring);
    CHECK(view.occupancy == 4);
    CHECK(view.referenced_columns == 0);
    strata::studio::set_history_enabled(fixture.model, false);
    CHECK(fixture.model.state.simulation->snapshot_ring() == nullptr);
}

TEST_CASE("a recording is truncated by a rewind, saved, loaded and replayed with matching hashes") {
    Fixture fixture;
    fixture.start(true);
    strata::studio::start_recording(fixture.model);
    fixture.step(20);
    CHECK(fixture.model.replay.recording_data.frames.size() == 20);
    CHECK(fixture.model.replay.recording_data.hashes.size() == 21);
    REQUIRE(strata::studio::rewind_to_tick(fixture.model, 12));
    CHECK(fixture.model.replay.recording_data.frames.size() == 12);
    CHECK(fixture.model.replay.recording_data.hashes.size() == 13);
    fixture.step(8);
    CHECK(fixture.model.replay.recording_data.frames.size() == 20);
    const std::uint64_t final_hash = fixture.hash();
    strata::studio::stop_recording(fixture.model);

    const std::filesystem::path file = scratch_file("recording.rec");
    fixture.model.replay.file_path = file.string();
    REQUIRE(strata::studio::save_current_recording(fixture.model));
    REQUIRE(strata::studio::load_recording_file(fixture.model));
    CHECK(fixture.model.replay.playback);
    CHECK(fixture.model.state.tick == 0);
    fixture.model.playing = true;
    fixture.step(20);
    CHECK_FALSE(fixture.model.replay.playback_divergence.has_value());
    CHECK_FALSE(fixture.model.playing);
    CHECK(fixture.hash() == final_hash);
    std::filesystem::remove(file);
}

TEST_CASE("a playback against a corrupted recording reports the first diverging tick") {
    Fixture fixture;
    fixture.start(true);
    strata::studio::start_recording(fixture.model);
    fixture.step(15);
    strata::studio::stop_recording(fixture.model);
    fixture.model.replay.recording_data.hashes[9] ^= 1;
    const std::filesystem::path file = scratch_file("corrupt.rec");
    fixture.model.replay.file_path = file.string();
    REQUIRE(strata::studio::save_current_recording(fixture.model));
    REQUIRE(strata::studio::load_recording_file(fixture.model));
    fixture.step(15);
    REQUIRE(fixture.model.replay.playback_divergence.has_value());
    CHECK(fixture.model.replay.playback_divergence->tick == 9);
    std::filesystem::remove(file);
}

namespace {

std::optional<strata::sim::ComponentEdit> first_float_edit(const Fixture& fixture, float value) {
    const strata::sim::SceneSimulation& simulation = *fixture.model.state.simulation;
    const strata::ecs::Entity entity = strata::studio::lowest_live_entity(fixture.model);
    for (strata::ecs::ComponentId id = 0; id < simulation.world().components().count(); ++id) {
        const strata::ecs::ComponentReflection* reflection = simulation.reflection().find(id);
        if (reflection == nullptr || !simulation.world().has_id(entity, id)) {
            continue;
        }
        for (const strata::ecs::FieldInfo& field : reflection->fields) {
            if (field.type == strata::ecs::FieldType::f32) {
                return strata::sim::ComponentEdit{entity, id, field.offset, field.type,
                                                  std::bit_cast<std::uint32_t>(value)};
            }
        }
    }
    return std::nullopt;
}

}

TEST_CASE("toolbar play and step replay the logged edits after a rewind, like the scrubber step") {
    Fixture fixture;
    fixture.start(true);
    fixture.step(10);
    const auto edit = first_float_edit(fixture, 123.0F);
    REQUIRE(edit.has_value());
    strata::sim::queue_component_edit(fixture.model.state, *edit);
    fixture.step(12);
    REQUIRE(fixture.model.state.tick == 22);
    const std::uint64_t edited_hash = fixture.hash();
    REQUIRE(fixture.model.replay.input_log.size() == 1);
    REQUIRE(fixture.model.replay.high_water == 22);

    SECTION("the toolbar step path") {
        REQUIRE(strata::studio::rewind_to_tick(fixture.model, 5));
        fixture.step(17);
        CHECK(fixture.model.state.tick == 22);
        CHECK(fixture.hash() == edited_hash);
        CHECK(fixture.model.replay.input_log.size() == 1);
        CHECK(fixture.model.replay.high_water == 22);
    }
    SECTION("the toolbar play path") {
        REQUIRE(strata::studio::rewind_to_tick(fixture.model, 5));
        fixture.model.playing = true;
        fixture.model.time_scale_index = strata::studio::default_time_scale_index;
        for (int frame = 0; frame < 17; ++frame) {
            strata::studio::advance_real_time(fixture.model, 1.0 / 60.0 + 1.0e-6);
        }
        CHECK(fixture.model.state.tick == 22);
        CHECK(fixture.hash() == edited_hash);
        CHECK(fixture.model.replay.input_log.size() == 1);
    }
    SECTION("the scrubber step path") {
        REQUIRE(strata::studio::rewind_to_tick(fixture.model, 5));
        REQUIRE(strata::studio::jump_to_tick(fixture.model, 22));
        CHECK(fixture.hash() == edited_hash);
        CHECK(fixture.model.replay.input_log.size() == 1);
    }
    SECTION("a new edit after the rewind starts a new timeline and drops the old one") {
        REQUIRE(strata::studio::rewind_to_tick(fixture.model, 5));
        const auto other = first_float_edit(fixture, 77.0F);
        REQUIRE(other.has_value());
        strata::sim::queue_component_edit(fixture.model.state, *other);
        fixture.step(17);
        CHECK(fixture.hash() != edited_hash);
        REQUIRE(fixture.model.replay.input_log.size() == 1);
        CHECK(fixture.model.replay.input_log.front().tick == 5);
    }
}

TEST_CASE("the monitor counters follow a rewind of more than the displayed window", "[cross_thread]") {
    Fixture fixture;
    fixture.start(true, 240);
    strata::studio::enable_monitor(fixture.model, 2);
    fixture.run_recorded(200);
    strata::studio::DeterminismMonitor& monitor = fixture.model.monitor;
    REQUIRE(monitor.compared_ticks() == 201);
    REQUIRE(monitor.matching_ticks() == 201);
    REQUIRE(strata::studio::rewind_to_tick(fixture.model, 30));
    CHECK(monitor.shadow_tick() == 30);
    CHECK(monitor.compared_ticks() == 31);
    CHECK(monitor.matching_ticks() == 31);
    CHECK(monitor.entries().size() <= strata::studio::monitor_history_capacity);
    strata::studio::service_monitor(fixture.model);
    strata::studio::service_monitor(fixture.model);
    CHECK(monitor.compared_ticks() == 31);
    CHECK(monitor.matching_ticks() == 31);
    CHECK(monitor.entries().size() == 1);
    CHECK(monitor.entries().back().tick == 30);
    fixture.step(20);
    CHECK(monitor.compared_ticks() == 51);
    CHECK(monitor.matching_ticks() == 51);
    CHECK(monitor.entries().back().tick == 50);
    CHECK_FALSE(monitor.first_divergence().has_value());
    REQUIRE(strata::studio::rewind_to_tick(fixture.model, 12));
    strata::studio::service_monitor(fixture.model);
    CHECK(monitor.compared_ticks() == 13);
    CHECK(monitor.matching_ticks() == 13);
    fixture.step(5);
    CHECK(monitor.compared_ticks() == 18);
    CHECK(monitor.matching_ticks() == 18);
}

TEST_CASE("the monitor ledger keeps counting past its capacity", "[cross_thread]") {
    Fixture fixture;
    fixture.start(true, 16);
    strata::studio::enable_monitor(fixture.model, 2);
    fixture.run_recorded(static_cast<std::uint64_t>(strata::studio::monitor_ledger_capacity) + 60);
    strata::studio::DeterminismMonitor& monitor = fixture.model.monitor;
    const std::uint64_t expected = strata::studio::monitor_ledger_capacity + 61;
    CHECK(monitor.compared_ticks() == expected);
    CHECK(monitor.matching_ticks() == expected);
    const std::uint64_t tick = fixture.model.state.tick;
    REQUIRE(strata::studio::rewind_to_tick(fixture.model, tick - 10));
    CHECK(monitor.compared_ticks() == expected - 10);
    CHECK(monitor.matching_ticks() == expected - 10);
}
