#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "ecs_test_components.h"
#include "strata/ecs/command_buffer.h"
#include "strata/ecs/query.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/system_params.h"
#include "strata/ecs/world.h"

using namespace strata::ecs;
using strata_test::Counter;
using strata_test::Frozen;
using strata_test::Gravity;
using strata_test::Health;
using strata_test::Position;
using strata_test::Velocity;

namespace {

void register_all(World& world) {
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<Health>();
    world.register_component<Frozen>();
}

template <typename Context>
concept GetsMutableComponentsThroughContext = requires(Context& context, Entity entity) {
    context.world().template get_mut<Position>(entity);
};

template <typename Context>
concept SetsComponentsThroughContext = requires(Context& context, Entity entity, const Position& value) {
    context.world().set(entity, value);
};

template <typename Context>
concept ViewsChunksForWriteThroughContext =
    requires(Context& context, Query<Write<Position>>& query, const QueryChunk& chunk) {
        query.view(context.world(), chunk);
    };

template <typename Context>
concept WritesResourcesThroughContext = requires(Context& context) {
    context.world().template resource_mut<Gravity>();
};

struct MutableWorldContext {
    World& world();
};

std::vector<std::int32_t> health_by_entity_index(const World& world) {
    std::vector<std::int32_t> values(world.entity_table().records().size(), -1);
    for (std::uint32_t index = 0; index < values.size(); ++index) {
        const Entity entity{index, world.entity_table().record(index).generation};
        if (const Health* health = world.get<Health>(entity)) {
            values[index] = health->value;
        }
    }
    return values;
}

}

TEST_CASE("deferred creates receive entity indices in canonical key order, not recording order") {
    World world;
    register_all(world);
    CommandBuffer buffer = world.make_command_buffer();
    buffer.at(CommandKey{.system = 1, .loop = 0, .archetype = 1, .chunk = 0, .row = 5}).create(Health{105});
    buffer.at(CommandKey{.system = 0, .loop = 0, .archetype = 1, .chunk = 2, .row = 0}).create(Health{20});
    buffer.at(CommandKey{.system = 1, .loop = 0, .archetype = 1, .chunk = 0, .row = 1}).create(Health{101});
    buffer.at(CommandKey{.system = 0, .loop = 0, .archetype = 1, .chunk = 0, .row = 7}).create(Health{7});
    CHECK(world.entity_count() == 0);
    world.apply_commands(buffer);
    CHECK(health_by_entity_index(world) == std::vector<std::int32_t>{7, 20, 101, 105});
}

TEST_CASE("splitting commands across buffers does not change the result") {
    const auto build = [](bool split) {
        World world;
        register_all(world);
        std::vector<Entity> initial;
        for (int index = 0; index < 50; ++index) {
            initial.push_back(world.create_with(Health{index}, Position{}));
        }
        CommandBuffer first = world.make_command_buffer();
        CommandBuffer second = world.make_command_buffer();
        for (std::uint32_t row = 0; row < 50; ++row) {
            CommandBuffer& target = (split && row % 2 == 1) ? second : first;
            const CommandKey key{.system = 0, .loop = 0, .archetype = 1, .chunk = 0, .row = 49 - row};
            if (row % 3 == 0) {
                target.at(key).destroy(initial[row]);
            } else if (row % 3 == 1) {
                target.at(key).create(Health{static_cast<std::int32_t>(1000 + row)});
            } else {
                target.at(key).add(initial[row], Velocity{static_cast<float>(row), 0.0F});
                target.at(key).remove<Position>(initial[row]);
            }
        }
        CommandBuffer* const buffers[] = {&first, &second};
        world.apply_commands(buffers);
        return world.state_hash();
    };
    CHECK(build(false) == build(true));
}

TEST_CASE("a create in a short buffer followed by records of a longer buffer applies cleanly") {
    World world;
    register_all(world);
    CommandBuffer short_buffer = world.make_command_buffer();
    CommandBuffer long_buffer = world.make_command_buffer();
    for (std::uint32_t row = 0; row < 20; ++row) {
        long_buffer.at(CommandKey{.system = 0, .loop = 0, .archetype = 1, .chunk = 0, .row = 9}).create(Health{static_cast<std::int32_t>(row)});
    }
    short_buffer.at(CommandKey{.system = 0, .loop = 0, .archetype = 1, .chunk = 0, .row = 3}).create(Position{});
    CommandBuffer* const buffers[] = {&short_buffer, &long_buffer};
    world.apply_commands(buffers);
    CHECK(world.entity_count() == 21);
    CHECK(world.has<Position>(Entity{0, 0}));
    CHECK(world.get<Health>(Entity{20, 0})->value == 19);
}

TEST_CASE("pending entities accept further commands and stale handles are ignored") {
    World world;
    register_all(world);
    const Entity victim = world.create_with(Health{1});
    CommandBuffer buffer = world.make_command_buffer();
    auto recorder = buffer.at(CommandKey{0});
    const PendingEntity spawned = recorder.create(Position{1.0F, 2.0F});
    recorder.add(spawned, Health{42});
    recorder.add(spawned, Frozen{});
    recorder.destroy(victim);
    recorder.destroy(victim);
    recorder.add(victim, Velocity{});
    world.apply_commands(buffer);
    CHECK_FALSE(world.alive(victim));
    CHECK(world.entity_count() == 1);
    Query<Read<Position>, Read<Health>, With<Frozen>> query(world);
    CHECK(query.count(world) == 1);
}

TEST_CASE("a system body cannot write the world past the versioned query and resource paths") {
    CHECK(GetsMutableComponentsThroughContext<MutableWorldContext>);
    CHECK(SetsComponentsThroughContext<MutableWorldContext>);
    CHECK(ViewsChunksForWriteThroughContext<MutableWorldContext>);
    CHECK(WritesResourcesThroughContext<MutableWorldContext>);
    CHECK_FALSE(GetsMutableComponentsThroughContext<SystemContext>);
    CHECK_FALSE(SetsComponentsThroughContext<SystemContext>);
    CHECK_FALSE(ViewsChunksForWriteThroughContext<SystemContext>);
    CHECK_FALSE(WritesResourcesThroughContext<SystemContext>);
}

TEST_CASE("a create followed by adds lands directly in the final archetype") {
    World world;
    register_all(world);
    CommandBuffer buffer = world.make_command_buffer();
    buffer.at(CommandKey{0}).create(Position{}, Velocity{}, Health{3});
    world.apply_commands(buffer);
    CHECK(world.archetype_count() == 2);
}

TEST_CASE("the scheduler runs systems in registration order and records their access") {
    World world;
    register_all(world);
    world.insert_resource(Gravity{2.0F});
    world.insert_resource(Counter{0});
    for (int index = 0; index < 4; ++index) {
        world.create_with(Position{}, Velocity{});
    }
    Scheduler scheduler;
    std::vector<std::string> trace;
    scheduler.add_system<Query<Write<Velocity>>, Res<Gravity>>(
        world, "gravity", [&trace](SystemContext& context, auto& query, auto& gravity) {
            trace.push_back("gravity");
            query.for_each_chunk(context, [&gravity](const auto& view) {
                for (Velocity& velocity : view.template write<Velocity>()) {
                    velocity.y -= gravity->strength;
                }
            });
        });
    scheduler.add_system<Query<Read<Velocity>, Write<Position>>, ResMut<Counter>>(
        world, "integrate", [&trace](SystemContext& context, auto& query, auto& counter) {
            trace.push_back("integrate");
            ++counter->value;
            query.for_each_chunk(context, [](const auto& view) {
                const auto velocities = view.template read<Velocity>();
                const auto positions = view.template write<Position>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    positions[row].y += velocities[row].y;
                }
            });
        });
    scheduler.add_system<Query<Read<Position>>, Commands>(
        world, "spawn", [&trace](SystemContext&, auto&, Commands& commands) {
            trace.push_back("spawn");
            commands.outside_iteration().create(Health{1});
        });
    scheduler.run(world);
    scheduler.run(world);
    CHECK(trace == std::vector<std::string>{"gravity", "integrate", "spawn", "gravity", "integrate", "spawn"});
    CHECK(world.tick() == 2);
    CHECK(world.resource<Counter>()->value == 2);
    CHECK(world.entity_count() == 6);
    Query<Read<Position>> positions(world);
    positions.for_each_chunk(world, [](const auto& view) {
        for (const Position& position : view.template read<Position>()) {
            CHECK(position.y == -6.0F);
        }
    });
    const SystemAccess& gravity = scheduler.system(0).access;
    const SystemAccess& integrate = scheduler.system(1).access;
    const SystemAccess& spawn = scheduler.system(2).access;
    CHECK(gravity.component_writes.test(world.component_id<Velocity>()));
    CHECK(gravity.resource_reads.test(world.resource_id<Gravity>()));
    CHECK(integrate.component_reads.test(world.component_id<Velocity>()));
    CHECK(integrate.resource_writes.test(world.resource_id<Counter>()));
    CHECK(spawn.records_commands);
    CHECK(gravity.conflicts_with(integrate));
    CHECK(integrate.conflicts_with(spawn));
    CHECK_FALSE(gravity.conflicts_with(spawn));
    CHECK(scheduler.system(1).name == "integrate");
}

TEST_CASE("systems see changes made by other systems since their last run") {
    World world;
    register_all(world);
    std::vector<Entity> entities;
    for (int index = 0; index < 1200; ++index) {
        entities.push_back(world.create_with(Position{}, Velocity{}));
    }
    Scheduler scheduler;
    std::vector<std::size_t> seen_chunks;
    scheduler.add_system<Query<Read<Position>, Changed<Velocity>>>(
        world, "observer", [&seen_chunks](SystemContext& context, auto& query) {
            std::size_t chunks = 0;
            query.for_each_chunk(context, [&chunks](const auto&) { ++chunks; });
            seen_chunks.push_back(chunks);
        });
    scheduler.add_system<Query<Write<Velocity>>>(world, "late_writer", [](SystemContext& context, auto& query) {
        if (context.tick() == 1) {
            query.for_each_chunk(context, [](const auto& view) { view.template write<Velocity>()[0].x = 1.0F; });
        }
    });
    scheduler.run(world);
    scheduler.run(world);
    scheduler.run(world);
    const std::size_t chunk_count = world.archetype(1).chunk_count();
    CHECK(seen_chunks == std::vector<std::size_t>{chunk_count, 0, chunk_count});
}

TEST_CASE("the state hash repeats for identical operations and reacts to a single byte") {
    const auto build = [](std::uint64_t seed, float tweak) {
        World world(seed);
        register_all(world);
        world.insert_resource(Gravity{9.81F});
        std::vector<Entity> entities;
        for (int index = 0; index < 600; ++index) {
            entities.push_back(world.create_with(Position{static_cast<float>(index), 0.0F}, Health{index}));
        }
        for (int index = 0; index < 600; index += 7) {
            world.destroy(entities[static_cast<std::size_t>(index)]);
        }
        world.add(entities[5], Frozen{});
        world.get_mut<Position>(entities[300])->y = tweak;
        return world.state_hash();
    };
    CHECK(build(1, 0.0F) == build(1, 0.0F));
    CHECK(build(1, 0.0F) != build(1, -0.0F));
    CHECK(build(1, 0.0F) != build(2, 0.0F));

    World a;
    World b;
    register_all(a);
    register_all(b);
    a.create_with(Health{1});
    b.create_with(Health{1});
    CHECK(a.state_hash() == b.state_hash());
    a.insert_resource(Counter{1});
    b.insert_resource(Counter{2});
    CHECK(a.state_hash() != b.state_hash());
    b.resource_mut<Counter>()->value = 1;
    CHECK(a.state_hash() == b.state_hash());
    const Entity extra = b.create();
    CHECK(a.state_hash() != b.state_hash());
    b.destroy(extra);
    CHECK(a.state_hash() != b.state_hash());
}

TEST_CASE("random streams are keyed by seed, tick, system and entity") {
    World world(5);
    const Entity entity{3, 1};
    const auto draw = [&](std::uint32_t system, Entity subject) { return world.random_stream(system, subject).next_u32(); };
    const std::uint32_t base = draw(0, entity);
    CHECK(draw(0, entity) == base);
    CHECK(draw(1, entity) != base);
    CHECK(draw(0, Entity{3, 2}) != base);
    CHECK(draw(0, Entity{4, 1}) != base);
    world.advance_tick();
    CHECK(draw(0, entity) != base);
}
