#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "strata/core/pcg32.h"
#include "strata/ecs/query.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/snapshot_ring.h"
#include "strata/ecs/world.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/physics_components.h"
#include "strata/sim/physics_debug.h"
#include "scene_catalog_fixture.h"
#include "strata/sim/strata_workloads.h"

namespace {

using strata::ecs::SnapshotMode;
using strata::ecs::SnapshotRing;
using strata::sim::InputFrame;
using strata::sim::SceneState;
using strata::sim::WorkloadId;

constexpr std::uint32_t rollback_ticks = 8;

struct Health {
    std::int32_t value = 0;
};

struct Armor {
    std::int32_t value = 0;
};

struct Shield {
    std::int32_t value = 0;
};

strata::jobs::ThreadPool make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return strata::jobs::ThreadPool(options);
}

const strata::sim::SceneDefinition& scene_named(std::string_view name) {
    const strata::sim::SceneDefinition* scene = strata::tests::builtin_catalog().find(name);
    REQUIRE(scene != nullptr);
    return *scene;
}

SceneState make_state(const strata::sim::SceneDefinition& scene, std::uint32_t entities, std::uint64_t seed,
                      strata::jobs::ThreadPool* pool, strata::sim::SnapshotSettings snapshots) {
    SceneState state;
    state.seed = seed;
    state.threads = pool == nullptr ? 1 : pool->thread_count();
    state.pool = pool;
    state.entity_count = entities;
    state.snapshots = snapshots;
    strata::sim::ensure_simulation(scene, state);
    return state;
}

std::uint64_t hash_of(const SceneState& state) { return state.simulation->world().state_hash(); }

std::vector<std::uint64_t> scene_stream(const strata::sim::SceneDefinition& scene, std::uint32_t entities,
                                        std::uint64_t seed, std::uint64_t ticks, strata::jobs::ThreadPool* pool,
                                        strata::sim::SnapshotSettings snapshots) {
    SceneState state = make_state(scene, entities, seed, pool, snapshots);
    std::vector<std::uint64_t> hashes{hash_of(state)};
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(scene, state));
        hashes.push_back(hash_of(state));
    }
    return hashes;
}

void check_scene_rollback(std::string_view name, std::uint32_t entities, std::uint64_t ticks,
                          std::uint32_t record_threads, std::uint32_t resimulate_threads, SnapshotMode mode) {
    const strata::sim::SceneDefinition& scene = scene_named(name);
    strata::jobs::ThreadPool record_pool = make_pool(record_threads);
    strata::jobs::ThreadPool resimulate_pool = make_pool(resimulate_threads);
    const std::vector<std::uint64_t> plain = scene_stream(scene, entities, 3, ticks, &record_pool, {});
    const strata::sim::SnapshotSettings snapshots{rollback_ticks + 1, mode, true};
    SceneState state = make_state(scene, entities, 3, &record_pool, snapshots);
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(scene, state));
        REQUIRE(hash_of(state) == plain[tick + 1]);
    }
    const std::uint64_t restore_tick = ticks - rollback_ticks;
    REQUIRE(strata::sim::restore_scene_to_tick(state, restore_tick));
    CHECK(state.tick == restore_tick);
    CHECK(hash_of(state) == plain[restore_tick]);
    state.pool = &resimulate_pool;
    state.threads = resimulate_threads;
    for (std::uint64_t tick = restore_tick; tick < ticks; ++tick) {
        strata::sim::resimulate_scene_to_tick(scene, state, tick + 1);
        REQUIRE(hash_of(state) == plain[tick + 1]);
    }
}

struct WorkloadUnderTest {
    std::unique_ptr<strata::sim::Workload> workload;
    strata::sim::SnapshotTarget target;
};

WorkloadUnderTest make_workload(WorkloadId id, std::uint32_t entities, strata::jobs::ThreadPool& pool,
                                std::uint32_t changed_percent = 100) {
    strata::sim::WorkloadConfig config;
    config.seed = 5;
    config.entity_count = entities;
    config.threads = pool.thread_count();
    config.pool = &pool;
    config.changed_chunk_percent = changed_percent;
    WorkloadUnderTest result;
    result.workload = strata::sim::make_strata_workload(id, config);
    REQUIRE(result.workload != nullptr);
    result.target = result.workload->snapshot_target();
    REQUIRE(result.target.world != nullptr);
    REQUIRE(result.target.scheduler != nullptr);
    return result;
}

std::vector<std::uint64_t> workload_stream(WorkloadId id, std::uint32_t entities, std::uint64_t ticks,
                                           strata::jobs::ThreadPool& pool, std::uint32_t changed_percent = 100) {
    WorkloadUnderTest run = make_workload(id, entities, pool, changed_percent);
    std::vector<std::uint64_t> hashes{run.target.world->state_hash()};
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        run.workload->step();
        hashes.push_back(run.target.world->state_hash());
    }
    return hashes;
}

void check_workload_rollback(WorkloadId id, std::uint32_t entities, std::uint64_t ticks, std::uint32_t threads,
                             SnapshotMode mode, std::uint32_t changed_percent = 100) {
    strata::jobs::ThreadPool pool = make_pool(threads);
    const std::vector<std::uint64_t> plain = workload_stream(id, entities, ticks, pool, changed_percent);
    WorkloadUnderTest run = make_workload(id, entities, pool, changed_percent);
    SnapshotRing ring(rollback_ticks + 1, mode);
    static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        run.workload->step();
        static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
        REQUIRE(run.target.world->state_hash() == plain[tick + 1]);
    }
    const std::uint64_t restore_tick = ticks - rollback_ticks;
    REQUIRE(ring.restore(*run.target.world, run.target.scheduler, restore_tick));
    CHECK(run.target.world->tick() == restore_tick);
    CHECK(run.target.world->state_hash() == plain[restore_tick]);
    for (std::uint64_t tick = restore_tick; tick < ticks; ++tick) {
        run.workload->step();
        static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
        REQUIRE(run.target.world->state_hash() == plain[tick + 1]);
    }
}

struct WarmStartCensus {
    std::size_t entries = 0;
    std::size_t nonzero_impulses = 0;
};

WarmStartCensus count_warm_starts(strata::ecs::World& world) {
    WarmStartCensus census;
    strata::ecs::Query<strata::ecs::Read<strata::sim::physics::ContactCache>> query(world);
    query.for_each_chunk(world, [&census](const auto& view) {
        for (const strata::sim::physics::ContactCache& cache : view.template read<strata::sim::physics::ContactCache>()) {
            for (std::uint32_t slot = 0; slot < cache.count; ++slot) {
                ++census.entries;
                census.nonzero_impulses += cache.slots[slot].normal_impulse != 0.0F ? 1U : 0U;
            }
        }
    });
    return census;
}

void clear_warm_starts(strata::ecs::World& world) {
    strata::ecs::Query<strata::ecs::Write<strata::sim::physics::ContactCache>> query(world);
    query.for_each_chunk(world, [](const auto& view) {
        for (strata::sim::physics::ContactCache& cache : view.template write<strata::sim::physics::ContactCache>()) {
            cache = strata::sim::physics::ContactCache{};
        }
    });
}

void check_rubble_rollback_restores_warm_starts(std::uint32_t threads, SnapshotMode mode) {
    const strata::sim::SceneDefinition& scene = scene_named("rubble");
    strata::jobs::ThreadPool pool = make_pool(threads);
    constexpr std::uint32_t entities = 1500;
    constexpr std::uint64_t ticks = 40;
    const std::vector<std::uint64_t> plain = scene_stream(scene, entities, 3, ticks, &pool, {});
    SceneState state = make_state(scene, entities, 3, &pool, {rollback_ticks + 1, mode, true});
    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(scene, state));
    }
    const std::uint64_t restore_tick = ticks - rollback_ticks;
    REQUIRE(strata::sim::restore_scene_to_tick(state, restore_tick));
    REQUIRE(hash_of(state) == plain[restore_tick]);
    const WarmStartCensus census = count_warm_starts(state.simulation->world());
    CHECK(census.entries > 1000);
    CHECK(census.nonzero_impulses > 1000);
    clear_warm_starts(state.simulation->world());
    CHECK(hash_of(state) != plain[restore_tick]);
    strata::sim::resimulate_scene_to_tick(scene, state, ticks);
    CHECK(hash_of(state) != plain[ticks]);
    REQUIRE(strata::sim::restore_scene_to_tick(state, restore_tick));
    CHECK(hash_of(state) == plain[restore_tick]);
    strata::sim::resimulate_scene_to_tick(scene, state, ticks);
    CHECK(hash_of(state) == plain[ticks]);
    const strata::sim::physics::PhysicsFrame* frame = strata::sim::scene_physics_frame(*state.simulation);
    REQUIRE(frame != nullptr);
    CHECK(frame->contacts().size() > 1000);
}

std::vector<std::uint64_t> held_ticks(const SnapshotRing& ring) {
    std::vector<std::uint64_t> ticks;
    for (std::uint32_t age = 0; age < ring.occupancy(); ++age) {
        ticks.push_back(ring.slot_stats(age).tick);
    }
    return ticks;
}

}

TEST_CASE("archetypes created after a snapshot are removed on restore and queries rescan", "[snapshot]") {
    strata::ecs::World world(11);
    world.register_component<Health>();
    world.register_component<Armor>();
    world.register_component<Shield>();
    std::vector<strata::ecs::Entity> entities;
    for (std::int32_t index = 0; index < 600; ++index) {
        entities.push_back(world.create_with(Health{index}));
    }
    strata::ecs::Query<strata::ecs::Read<Health>> health_query(world);
    strata::ecs::Query<strata::ecs::Read<Armor>> armor_query(world);
    strata::ecs::Query<strata::ecs::Read<Shield>> shield_query(world);
    CHECK(health_query.count(world) == 600);
    for (const SnapshotMode mode : {SnapshotMode::full, SnapshotMode::dirty}) {
        SnapshotRing ring(4, mode);
        const std::size_t archetypes_before = world.archetype_count();
        const std::uint64_t hash_before = world.state_hash();
        static_cast<void>(ring.take(world));
        for (std::size_t index = 0; index < 200; ++index) {
            world.add(entities[index], Armor{1});
        }
        world.destroy(entities[300]);
        static_cast<void>(world.create_with(Health{-1}, Shield{2}));
        CHECK(world.archetype_count() > archetypes_before);
        CHECK(armor_query.count(world) == 200);
        world.advance_tick();
        REQUIRE(ring.restore(world, nullptr, 0));
        CHECK(world.archetype_count() == archetypes_before);
        CHECK(world.state_hash() == hash_before);
        CHECK(armor_query.count(world) == 0);
        CHECK(health_query.count(world) == 600);
        static_cast<void>(world.create_with(Health{-2}, Shield{3}));
        CHECK(shield_query.count(world) == 1);
        CHECK(armor_query.count(world) == 0);
        world.destroy(world.create_with(Health{0}, Armor{0}));
        CHECK(world.alive(entities[300]));
        world.advance_tick();
        static_cast<void>(ring.take(world));
        REQUIRE(ring.restore(world, nullptr, 0));
        CHECK(world.state_hash() == hash_before);
    }
}

TEST_CASE("full and dirty snapshots restore the same world", "[snapshot]") {
    strata::jobs::ThreadPool pool = make_pool(1);
    std::vector<std::uint64_t> restored[2];
    const SnapshotMode modes[2] = {SnapshotMode::full, SnapshotMode::dirty};
    for (int index = 0; index < 2; ++index) {
        WorkloadUnderTest run = make_workload(WorkloadId::w4_churn, 3000, pool);
        SnapshotRing ring(20, modes[index]);
        static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
        for (int tick = 0; tick < 18; ++tick) {
            run.workload->step();
            static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
        }
        for (const std::uint64_t tick : {std::uint64_t{17}, std::uint64_t{9}, std::uint64_t{0}}) {
            REQUIRE(ring.restore(*run.target.world, run.target.scheduler, tick));
            restored[index].push_back(run.target.world->state_hash());
        }
    }
    CHECK(restored[0] == restored[1]);
}

TEST_CASE("restoring to the tick before the first archetype migration reproduces the stream", "[snapshot]") {
    strata::jobs::ThreadPool pool = make_pool(1);
    const std::vector<std::uint64_t> plain = workload_stream(WorkloadId::w4_churn, 2000, 30, pool);
    for (const SnapshotMode mode : {SnapshotMode::full, SnapshotMode::dirty}) {
        WorkloadUnderTest run = make_workload(WorkloadId::w4_churn, 2000, pool);
        SnapshotRing ring(40, mode);
        const std::size_t initial_archetypes = run.target.world->archetype_count();
        static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
        for (int tick = 0; tick < 30; ++tick) {
            run.workload->step();
        }
        CHECK(run.target.world->archetype_count() > initial_archetypes);
        REQUIRE(ring.restore(*run.target.world, run.target.scheduler, 0));
        CHECK(run.target.world->archetype_count() == initial_archetypes);
        CHECK(run.target.world->state_hash() == plain[0]);
        for (std::size_t tick = 0; tick < 30; ++tick) {
            run.workload->step();
            REQUIRE(run.target.world->state_hash() == plain[tick + 1]);
        }
    }
}

TEST_CASE("taking snapshots every tick does not change the hash stream", "[snapshot]") {
    for (const std::string_view name : {std::string_view("particles"), std::string_view("swarm")}) {
        const strata::sim::SceneDefinition& scene = scene_named(name);
        const std::vector<std::uint64_t> plain = scene_stream(scene, 1500, 2, 40, nullptr, {});
        for (const SnapshotMode mode : {SnapshotMode::full, SnapshotMode::dirty}) {
            CHECK(scene_stream(scene, 1500, 2, 40, nullptr, {4, mode, true}) == plain);
        }
    }
}

TEST_CASE("particles restores eight ticks back and resimulates at one thread", "[snapshot]") {
    check_scene_rollback("particles", 2000, 60, 1, 1, SnapshotMode::dirty);
    check_scene_rollback("particles", 2000, 60, 1, 1, SnapshotMode::full);
}

TEST_CASE("the first resting particles appear inside the rollback window", "[snapshot]") {
    const strata::sim::SceneDefinition& scene = scene_named("particles");
    const std::vector<std::uint64_t> plain = scene_stream(scene, 1500, 4, 200, nullptr, {});
    SceneState state = make_state(scene, 1500, 4, nullptr, {200, SnapshotMode::dirty, true});
    std::size_t archetypes_at_start = state.simulation->world().archetype_count();
    std::uint64_t first_new_archetype_tick = 0;
    for (std::uint64_t tick = 0; tick < 200; ++tick) {
        static_cast<void>(strata::sim::step_scene_tick(scene, state));
        if (first_new_archetype_tick == 0 && state.simulation->world().archetype_count() > archetypes_at_start) {
            first_new_archetype_tick = tick + 1;
        }
    }
    REQUIRE(first_new_archetype_tick > 0);
    const std::uint64_t restore_tick = first_new_archetype_tick - 1;
    REQUIRE(strata::sim::restore_scene_to_tick(state, restore_tick));
    CHECK(state.simulation->world().archetype_count() == archetypes_at_start);
    CHECK(hash_of(state) == plain[restore_tick]);
    strata::sim::resimulate_scene_to_tick(scene, state, 200);
    CHECK(hash_of(state) == plain[200]);
}

TEST_CASE("swarm restores eight ticks back and resimulates at one thread", "[snapshot]") {
    check_scene_rollback("swarm", 1500, 30, 1, 1, SnapshotMode::dirty);
    check_scene_rollback("swarm", 1500, 30, 1, 1, SnapshotMode::full);
}

TEST_CASE("rubble restores eight ticks back and resimulates at one thread", "[snapshot]") {
    check_scene_rollback("rubble", 1500, 40, 1, 1, SnapshotMode::dirty);
    check_scene_rollback("rubble", 1500, 40, 1, 1, SnapshotMode::full);
    check_workload_rollback(WorkloadId::w3_pile, 3000, 40, 1, SnapshotMode::dirty);
    check_workload_rollback(WorkloadId::w3_pile, 3000, 40, 1, SnapshotMode::dirty, 25);
}

TEST_CASE("rubble warm-start impulses are part of the restored state", "[snapshot]") {
    check_rubble_rollback_restores_warm_starts(1, SnapshotMode::dirty);
    check_rubble_rollback_restores_warm_starts(1, SnapshotMode::full);
}

TEST_CASE("W4 churn restores eight ticks back and resimulates at one thread", "[snapshot]") {
    check_workload_rollback(WorkloadId::w4_churn, 3000, 40, 1, SnapshotMode::dirty);
    check_workload_rollback(WorkloadId::w4_churn, 3000, 40, 1, SnapshotMode::full);
    check_workload_rollback(WorkloadId::w4_churn, 3000, 40, 1, SnapshotMode::dirty, 25);
}

TEST_CASE("W1 and W2 restore with a partial changed-chunk fraction", "[snapshot]") {
    check_workload_rollback(WorkloadId::w2_particles, 4000, 20, 1, SnapshotMode::dirty, 25);
    check_workload_rollback(WorkloadId::w1_flocking, 2000, 20, 1, SnapshotMode::dirty, 25);
}

TEST_CASE("a partial changed-chunk fraction leaves the other chunks referenced", "[snapshot]") {
    strata::jobs::ThreadPool pool = make_pool(1);
    WorkloadUnderTest run = make_workload(WorkloadId::w2_particles, 20000, pool, 25);
    SnapshotRing ring(3, SnapshotMode::dirty);
    static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
    run.workload->step();
    static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
    run.workload->step();
    const strata::ecs::SnapshotSlotStats& stats = ring.take(*run.target.world, run.target.scheduler);
    CHECK(stats.dirty_chunk_ratio() > 0.15);
    CHECK(stats.dirty_chunk_ratio() < 0.35);
    CHECK(stats.referenced_columns > stats.copied_columns);
    CHECK(stats.copied_table_bytes == 0);
    run.workload->step();
    const auto restored = ring.restore(*run.target.world, run.target.scheduler, 2);
    REQUIRE(restored);
    CHECK(restored->skipped_columns > restored->copied_columns);
    CHECK(restored->skipped_pages == restored->copied_pages + restored->skipped_pages);
}

TEST_CASE("the block pool returns to its baseline after the ring wraps", "[snapshot]") {
    strata::jobs::ThreadPool pool = make_pool(1);
    for (const SnapshotMode mode : {SnapshotMode::full, SnapshotMode::dirty}) {
        WorkloadUnderTest run = make_workload(WorkloadId::w2_particles, 3000, pool);
        SnapshotRing ring(4, mode);
        for (int tick = 0; tick < 12; ++tick) {
            static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
            run.workload->step();
        }
        CHECK(ring.occupancy() == 4);
        const strata::ecs::SnapshotPoolStats warm = ring.pool_stats();
        const std::size_t growths = ring.storage_growths();
        std::size_t live_blocks_per_slot = 0;
        for (int tick = 0; tick < 40; ++tick) {
            const strata::ecs::SnapshotSlotStats& stats = ring.take(*run.target.world, run.target.scheduler);
            live_blocks_per_slot = stats.copied_columns + stats.referenced_columns + stats.copied_pages +
                                   stats.referenced_pages;
            run.workload->step();
        }
        const strata::ecs::SnapshotPoolStats steady = ring.pool_stats();
        CHECK(steady.carve_count == warm.carve_count);
        CHECK(steady.live_blocks == warm.live_blocks);
        CHECK(ring.storage_growths() == growths);
        if (mode == SnapshotMode::full) {
            CHECK(steady.live_blocks == 4 * live_blocks_per_slot);
        } else {
            CHECK(steady.live_blocks < 4 * live_blocks_per_slot);
        }
        ring.clear();
        const strata::ecs::SnapshotPoolStats empty = ring.pool_stats();
        CHECK(ring.occupancy() == 0);
        CHECK(empty.live_blocks == 0);
        CHECK(empty.live_payload_bytes == 0);
        CHECK(empty.live_block_bytes == 0);
        CHECK(empty.free_blocks == steady.free_blocks + steady.live_blocks);
        CHECK(empty.reserved_bytes == steady.reserved_bytes);
    }
}

TEST_CASE("restore evicts newer slots and dirty snapshots diff against the restored slot", "[snapshot]") {
    strata::jobs::ThreadPool pool = make_pool(1);
    const std::vector<std::uint64_t> plain = workload_stream(WorkloadId::w4_churn, 2000, 20, pool);
    WorkloadUnderTest run = make_workload(WorkloadId::w4_churn, 2000, pool);
    SnapshotRing ring(6, SnapshotMode::dirty);
    static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
    for (int tick = 0; tick < 10; ++tick) {
        run.workload->step();
        static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
    }
    CHECK(held_ticks(ring) == std::vector<std::uint64_t>{5, 6, 7, 8, 9, 10});
    CHECK_FALSE(ring.restore(*run.target.world, run.target.scheduler, 4));
    const auto restored = ring.restore(*run.target.world, run.target.scheduler, 7);
    REQUIRE(restored);
    CHECK(restored->evicted_slots == 3);
    CHECK(held_ticks(ring) == std::vector<std::uint64_t>{5, 6, 7});
    for (std::uint64_t tick = 7; tick < 20; ++tick) {
        run.workload->step();
        static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
        REQUIRE(run.target.world->state_hash() == plain[tick + 1]);
    }
    REQUIRE(ring.restore(*run.target.world, run.target.scheduler, 15));
    CHECK(run.target.world->state_hash() == plain[15]);
}

TEST_CASE("inputs inside the window are replayed from history unless replaced", "[snapshot]") {
    const strata::sim::SceneDefinition& scene = scene_named("particles");
    SceneState state = make_state(scene, 1500, 6, nullptr, {10, SnapshotMode::dirty, true});
    const strata::ecs::ComponentReflection* emitter = nullptr;
    for (const strata::ecs::ComponentReflection& reflection : state.simulation->reflection().all()) {
        if (reflection.name == "Emitter") {
            emitter = &reflection;
        }
    }
    REQUIRE(emitter != nullptr);
    REQUIRE_FALSE(emitter->fields.empty());
    const strata::sim::ComponentEdit edit{strata::ecs::Entity{0, 0}, emitter->component, emitter->fields[0].offset,
                                          strata::ecs::FieldType::f32, std::bit_cast<std::uint32_t>(321.5F)};
    for (int tick = 0; tick < 12; ++tick) {
        if (tick == 7) {
            strata::sim::queue_component_edit(state, edit);
        }
        static_cast<void>(strata::sim::step_scene_tick(scene, state));
    }
    const std::uint64_t edited = hash_of(state);
    REQUIRE(strata::sim::restore_scene_to_tick(state, 5));
    strata::sim::resimulate_scene_to_tick(scene, state, 12);
    CHECK(hash_of(state) == edited);
    REQUIRE(strata::sim::restore_scene_to_tick(state, 5));
    InputFrame replacement;
    replacement.tick = 7;
    const InputFrame replacements[] = {replacement};
    strata::sim::resimulate_scene_to_tick(scene, state, 12, replacements);
    CHECK(hash_of(state) != edited);
    CHECK(hash_of(state) == scene_stream(scene, 1500, 6, 12, nullptr, {})[12]);
}

TEST_CASE("random interleavings of ticks, snapshots and restores follow the hash stream", "[snapshot]") {
    strata::jobs::ThreadPool pool = make_pool(1);
    constexpr std::uint64_t horizon = 60;
    const std::vector<std::uint64_t> plain = workload_stream(WorkloadId::w4_churn, 1500, horizon, pool);
    const strata::sim::SceneDefinition& particles = scene_named("particles");
    const std::vector<std::uint64_t> particle_plain = scene_stream(particles, 1200, 9, horizon, nullptr, {});
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        strata::core::Pcg32 random(seed, 77);
        const SnapshotMode mode = seed % 2 == 0 ? SnapshotMode::full : SnapshotMode::dirty;
        WorkloadUnderTest run = make_workload(WorkloadId::w4_churn, 1500, pool);
        SnapshotRing ring(5, mode);
        SceneState state = make_state(particles, 1200, 9, nullptr, {5, mode, false});
        for (int operation = 0; operation < 300; ++operation) {
            const std::uint32_t choice = random.bounded(10);
            if (choice < 5) {
                if (run.target.world->tick() < horizon) {
                    run.workload->step();
                }
                if (state.tick < horizon) {
                    static_cast<void>(strata::sim::step_scene_tick(particles, state));
                }
            } else if (choice < 8) {
                static_cast<void>(ring.take(*run.target.world, run.target.scheduler));
                static_cast<void>(state.simulation->take_snapshot());
            } else {
                const std::vector<std::uint64_t> ticks = held_ticks(ring);
                if (!ticks.empty()) {
                    const std::uint64_t target = ticks[random.bounded(static_cast<std::uint32_t>(ticks.size()))];
                    REQUIRE(ring.restore(*run.target.world, run.target.scheduler, target));
                }
                const std::vector<std::uint64_t> scene_ticks = held_ticks(*state.simulation->snapshot_ring());
                if (!scene_ticks.empty()) {
                    const std::uint64_t target =
                        scene_ticks[random.bounded(static_cast<std::uint32_t>(scene_ticks.size()))];
                    REQUIRE(strata::sim::restore_scene_to_tick(state, target));
                }
            }
            REQUIRE(run.target.world->state_hash() == plain[run.target.world->tick()]);
            REQUIRE(hash_of(state) == particle_plain[state.tick]);
        }
        while (run.target.world->tick() < horizon) {
            run.workload->step();
        }
        strata::sim::resimulate_scene_to_tick(particles, state, horizon);
        CHECK(run.target.world->state_hash() == plain[horizon]);
        CHECK(hash_of(state) == particle_plain[horizon]);
        ring.clear();
        CHECK(ring.pool_stats().live_blocks == 0);
        CHECK(ring.pool_stats().live_payload_bytes == 0);
    }
}

TEST_CASE("particles, swarm and W4 roll back at eight threads", "[snapshot][cross_thread]") {
    check_scene_rollback("particles", 2000, 40, 8, 8, SnapshotMode::dirty);
    check_scene_rollback("swarm", 1500, 24, 8, 8, SnapshotMode::dirty);
    check_scene_rollback("swarm", 1500, 24, 8, 8, SnapshotMode::full);
    check_workload_rollback(WorkloadId::w4_churn, 3000, 30, 8, SnapshotMode::dirty);
    check_workload_rollback(WorkloadId::w4_churn, 3000, 30, 8, SnapshotMode::full);
}

TEST_CASE("rubble and W3 roll back at eight threads", "[snapshot][cross_thread]") {
    check_scene_rollback("rubble", 1500, 40, 8, 8, SnapshotMode::dirty);
    check_scene_rollback("rubble", 1500, 40, 8, 8, SnapshotMode::full);
    check_scene_rollback("rubble", 1500, 40, 1, 8, SnapshotMode::dirty);
    check_scene_rollback("rubble", 1500, 40, 8, 1, SnapshotMode::dirty);
    check_workload_rollback(WorkloadId::w3_pile, 3000, 40, 8, SnapshotMode::dirty);
    check_rubble_rollback_restores_warm_starts(8, SnapshotMode::dirty);
}

TEST_CASE("a snapshot taken at one thread count resimulates at another", "[snapshot][cross_thread]") {
    check_scene_rollback("particles", 2000, 30, 1, 8, SnapshotMode::dirty);
    check_scene_rollback("swarm", 1500, 24, 8, 1, SnapshotMode::dirty);
    check_scene_rollback("swarm", 1500, 24, 2, 8, SnapshotMode::full);
}
