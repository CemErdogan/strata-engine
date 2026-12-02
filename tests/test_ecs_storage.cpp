#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "ecs_test_components.h"
#include "strata/ecs/component.h"
#include "strata/ecs/query.h"
#include "strata/ecs/world.h"

using namespace strata::ecs;
using strata_test::Frozen;
using strata_test::Health;
using strata_test::Position;
using strata_test::Velocity;

namespace {

struct PaddedAfterByte {
    std::uint8_t flag;
    float value;
};

struct TrailingPadding {
    double value;
    std::uint32_t count;
};

struct HoldsPointer {
    int* pointer;
};

struct NestedWithoutPadding {
    Position position;
    std::uint32_t first;
    std::uint32_t second;
};

struct WithVirtual {
    virtual ~WithVirtual() = default;
    float value = 0.0F;
};

static_assert(DataComponent<Position>);
static_assert(DataComponent<NestedWithoutPadding>);
static_assert(DataComponent<Entity>);
static_assert(TagComponent<Frozen>);
static_assert(Component<Frozen>);
static_assert(!Component<PaddedAfterByte>);
static_assert(!Component<TrailingPadding>);
static_assert(!Component<HoldsPointer>);
static_assert(!Component<WithVirtual>);
static_assert(!Component<std::string>);

void register_all(World& world) {
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<Health>();
    world.register_component<Frozen>();
}

}

TEST_CASE("component ids follow registration order and re-registration is idempotent") {
    World world;
    CHECK(world.register_component<Velocity>() == 0);
    CHECK(world.register_component<Position>() == 1);
    CHECK(world.register_component<Frozen>() == 2);
    CHECK(world.register_component<Velocity>() == 0);
    CHECK(world.component_id<Position>() == 1);
    CHECK(world.components().info(2).size == 0);
    CHECK(world.components().info(1).size == sizeof(Position));
    CHECK(world.components().info(1).key.name.find("Position") != std::string_view::npos);
}

TEST_CASE("create and destroy track liveness and entity count") {
    World world;
    register_all(world);
    const Entity first = world.create_with(Position{1.0F, 2.0F});
    const Entity second = world.create();
    CHECK(world.alive(first));
    CHECK(world.alive(second));
    CHECK(world.entity_count() == 2);
    CHECK(world.destroy(first));
    CHECK_FALSE(world.alive(first));
    CHECK_FALSE(world.destroy(first));
    CHECK(world.entity_count() == 1);
    CHECK(world.get<Position>(first) == nullptr);
}

TEST_CASE("destroyed indices are reused last in first out with a new generation") {
    World world;
    register_all(world);
    std::vector<Entity> entities;
    for (int index = 0; index < 5; ++index) {
        entities.push_back(world.create());
    }
    world.destroy(entities[1]);
    world.destroy(entities[3]);
    world.destroy(entities[2]);
    const Entity reused_a = world.create();
    const Entity reused_b = world.create();
    const Entity reused_c = world.create();
    const Entity fresh = world.create();
    CHECK(reused_a.index == entities[2].index);
    CHECK(reused_b.index == entities[3].index);
    CHECK(reused_c.index == entities[1].index);
    CHECK(reused_a.generation == entities[2].generation + 1);
    CHECK(fresh.index == 5);
    CHECK_FALSE(world.alive(entities[2]));
    CHECK(world.alive(reused_a));
}

TEST_CASE("adding and removing components migrates between archetypes and keeps values") {
    World world;
    register_all(world);
    const Entity mover = world.create_with(Position{1.0F, 2.0F}, Health{7});
    const Entity neighbour = world.create_with(Position{3.0F, 4.0F}, Health{9});
    const std::size_t archetypes_before = world.archetype_count();
    CHECK(world.add(mover, Velocity{5.0F, 6.0F}));
    CHECK(world.archetype_count() == archetypes_before + 1);
    CHECK(world.has<Velocity>(mover));
    CHECK(world.get<Position>(mover)->x == 1.0F);
    CHECK(world.get<Health>(mover)->value == 7);
    CHECK(world.get<Velocity>(mover)->y == 6.0F);
    CHECK(world.get<Position>(neighbour)->y == 4.0F);
    CHECK(world.get<Health>(neighbour)->value == 9);
    CHECK(world.remove<Position>(mover));
    CHECK_FALSE(world.has<Position>(mover));
    CHECK(world.get<Velocity>(mover)->x == 5.0F);
    CHECK(world.get<Health>(mover)->value == 7);
    CHECK_FALSE(world.remove<Position>(mover));
    CHECK(world.add(mover, Frozen{}));
    CHECK(world.has<Frozen>(mover));
    CHECK(world.add(mover, Health{11}));
    CHECK(world.get<Health>(mover)->value == 11);
    const std::size_t archetypes_after = world.archetype_count();
    world.add(neighbour, Velocity{});
    world.remove<Position>(neighbour);
    world.add(neighbour, Frozen{});
    CHECK(world.archetype_count() == archetypes_after);
}

TEST_CASE("removing a row moves the last row of the last chunk into the hole") {
    World world;
    register_all(world);
    std::vector<Entity> entities;
    for (int index = 0; index < 3000; ++index) {
        entities.push_back(world.create_with(Health{index}));
    }
    const Archetype& archetype = world.archetype(1);
    const std::uint32_t capacity = archetype.chunk_capacity();
    REQUIRE(archetype.chunk_count() == (3000 + capacity - 1) / capacity);
    world.destroy(entities[0]);
    CHECK(archetype.entities(0)[0] == entities[2999]);
    CHECK(world.get<Health>(entities[2999])->value == 2999);
    for (int index = 1; index < 3000; ++index) {
        CHECK(world.get<Health>(entities[static_cast<std::size_t>(index)])->value == index);
    }
}

TEST_CASE("archetype statistics report chunks, fill ratio and bytes per entity") {
    World world;
    register_all(world);
    for (int index = 0; index < 2500; ++index) {
        world.create_with(Position{}, Velocity{});
    }
    const ArchetypeStats stats = world.archetype_stats(1);
    CHECK(stats.entity_count == 2500);
    CHECK(stats.bytes_per_entity == sizeof(Entity) + sizeof(Position) + sizeof(Velocity));
    CHECK(stats.chunk_capacity == 16384 / 24);
    CHECK(stats.chunk_count == (2500 + stats.chunk_capacity - 1) / stats.chunk_capacity);
    const double expected_fill = 2500.0 / static_cast<double>(stats.chunk_count * stats.chunk_capacity);
    CHECK(stats.fill_ratio == expected_fill);
    CHECK(world.all_archetype_stats().size() == world.archetype_count());
    CHECK(world.chunk_allocator().live_chunks() == stats.chunk_count);
}

TEST_CASE("queries match with and without filters and see archetypes created later") {
    World world;
    register_all(world);
    Query<Read<Position>, Without<Frozen>> moving(world);
    Query<Read<Position>, With<Frozen>> frozen(world);
    Query<Write<Position>, Read<Velocity>> movers(world);
    for (int index = 0; index < 10; ++index) {
        world.create_with(Position{static_cast<float>(index), 0.0F});
    }
    CHECK(moving.count(world) == 10);
    CHECK(frozen.count(world) == 0);
    for (int index = 0; index < 4; ++index) {
        world.create_with(Position{}, Frozen{});
    }
    for (int index = 0; index < 3; ++index) {
        world.create_with(Position{1.0F, 1.0F}, Velocity{2.0F, 3.0F});
    }
    CHECK(moving.count(world) == 13);
    CHECK(frozen.count(world) == 4);
    CHECK(movers.count(world) == 3);
    movers.for_each_chunk(world, [](const auto& view) {
        const auto velocities = view.template read<Velocity>();
        const auto positions = view.template write<Position>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            positions[row].x += velocities[row].x;
            positions[row].y += velocities[row].y;
        }
    });
    float sum = 0.0F;
    Query<Read<Position>, With<Velocity>> check(world);
    check.for_each_chunk(world, [&sum](const auto& view) {
        for (const Position& position : view.template read<Position>()) {
            sum += position.x + position.y;
        }
    });
    CHECK(sum == 3.0F * 7.0F);
}

TEST_CASE("chunk lists follow archetype creation order then chunk order") {
    World world;
    register_all(world);
    for (int index = 0; index < 2000; ++index) {
        world.create_with(Health{index});
    }
    for (int index = 0; index < 10; ++index) {
        world.create_with(Health{index}, Frozen{});
    }
    Query<Read<Health>> query(world);
    const auto chunks = query.chunks(world);
    REQUIRE(chunks.size() >= 3);
    for (std::size_t index = 1; index < chunks.size(); ++index) {
        const bool ordered = chunks[index - 1].archetype < chunks[index].archetype ||
                             (chunks[index - 1].archetype == chunks[index].archetype &&
                              chunks[index - 1].chunk < chunks[index].chunk);
        CHECK(ordered);
    }
    std::size_t rows = 0;
    for (const QueryChunk& chunk : chunks) {
        rows += query.view(world, chunk).size();
    }
    CHECK(rows == 2010);
}

TEST_CASE("changed filters select chunks whose column was written after a version") {
    World world;
    register_all(world);
    std::vector<Entity> entities;
    for (int index = 0; index < 1500; ++index) {
        entities.push_back(world.create_with(Position{}, Velocity{}));
    }
    Query<Read<Position>, Changed<Velocity>> changed(world);
    CHECK(changed.chunks(world, 0).size() == world.archetype(1).chunk_count());
    const std::uint64_t seen = world.change_version();
    CHECK(changed.chunks(world, seen).empty());
    world.begin_change_epoch();
    world.get_mut<Velocity>(entities[1400])->x = 1.0F;
    const auto dirty = changed.chunks(world, seen);
    REQUIRE(dirty.size() == 1);
    CHECK(dirty[0].chunk == world.entity_table().record(entities[1400].index).chunk);
    world.get<Velocity>(entities[0]);
    world.get_mut<Position>(entities[0]);
    CHECK(changed.chunks(world, seen).size() == 1);
    Query<Write<Velocity>> writer(world);
    world.begin_change_epoch();
    const std::uint64_t before_write = world.change_version() - 1;
    writer.for_each_chunk(world, [](const auto&) {});
    CHECK(changed.chunks(world, before_write).size() == world.archetype(1).chunk_count());
}

TEST_CASE("structural changes stamp the change version of the affected chunks") {
    World world;
    register_all(world);
    const Entity first = world.create_with(Velocity{});
    world.create_with(Velocity{});
    const std::uint64_t seen = world.change_version();
    Query<Changed<Velocity>> changed(world);
    CHECK(changed.chunks(world, seen).empty());
    world.begin_change_epoch();
    world.destroy(first);
    CHECK(changed.chunks(world, seen).size() == 1);
}

TEST_CASE("resources are typed singletons with read and write access") {
    World world;
    const ResourceId id = world.insert_resource(strata_test::Gravity{9.5F});
    CHECK(world.resource_id<strata_test::Gravity>() == id);
    CHECK(world.resource<strata_test::Gravity>()->strength == 9.5F);
    world.resource_mut<strata_test::Gravity>()->strength = 1.0F;
    CHECK(world.resource<strata_test::Gravity>()->strength == 1.0F);
    CHECK(world.resource<strata_test::Counter>() == nullptr);
    world.insert_resource(strata_test::Counter{3});
    CHECK(world.resource_id<strata_test::Counter>() == id + 1);
    world.insert_resource(strata_test::Gravity{2.0F});
    CHECK(world.resource<strata_test::Gravity>()->strength == 2.0F);
    CHECK(world.resources().count() == 2);
}
