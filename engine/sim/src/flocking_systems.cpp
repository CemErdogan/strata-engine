#include "strata/sim/flocking_systems.h"

#include <cstddef>

#include "strata/ecs/query.h"
#include "strata/ecs/system_params.h"
#include "strata/sim/workload_components.h"

namespace strata::sim {
namespace {

using namespace workloads;
using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using ecs::Without;
using ecs::Write;

using GridQuery = Query<Read<Position>, Read<Velocity>>;

template <bool assign_prefix_bases>
std::uint32_t size_chunk_bases(FlockingFrame& frame, const ecs::World& world,
                               const std::vector<ecs::QueryChunk>& chunks) {
    frame.chunk_base.assign(world.archetype_count(), std::vector<std::uint32_t>{});
    std::uint32_t total = 0;
    for (const ecs::QueryChunk& chunk : chunks) {
        std::vector<std::uint32_t>& bases = frame.chunk_base[chunk.archetype];
        if (bases.size() <= chunk.chunk) {
            bases.resize(static_cast<std::size_t>(chunk.chunk) + 1, 0);
        }
        if constexpr (assign_prefix_bases) {
            bases[chunk.chunk] = total;
        }
        total += world.archetype(chunk.archetype).chunk_size(chunk.chunk);
    }
    return total;
}

template <typename View>
void copy_chunk_into_snapshot(FlockingFrame& frame, const View& view, std::uint32_t base) {
    const auto positions = view.template read<Position>();
    const auto velocities = view.template read<Velocity>();
    for (std::uint32_t row = 0; row < view.size(); ++row) {
        frame.snapshot.set(base + row, positions[row], velocities[row]);
    }
}

void add_canonical_grid_system(ecs::World& world, ecs::Scheduler& scheduler, FlockingFrame& frame) {
    FlockingFrame* state = &frame;
    scheduler.add_system<GridQuery, ResMut<GridStamp>>(
        world, "grid_build", [state](SystemContext& context, auto& query, auto& stamp) {
            const std::vector<ecs::QueryChunk> chunks = query.chunks(context.world());
            state->snapshot.resize(size_chunk_bases<true>(*state, context.world(), chunks));
            query.for_each_chunk_parallel(context, [state](const auto& view) {
                copy_chunk_into_snapshot(*state, view, state->chunk_base[view.archetype_index()][view.chunk_index()]);
            });
            state->snapshot.finish_parallel(context.task_context(), context.job_label());
            stamp->tick = context.tick();
        });
}

void add_completion_grid_system(ecs::World& world, ecs::Scheduler& scheduler, FlockingFrame& frame) {
    FlockingFrame* state = &frame;
    scheduler.add_system<GridQuery, ResMut<GridStamp>>(
        world, "grid_build", [state](SystemContext& context, auto& query, auto& stamp) {
            const std::vector<ecs::QueryChunk> chunks = query.chunks(context.world());
            state->snapshot.resize(size_chunk_bases<false>(*state, context.world(), chunks));
            state->completion_cursor.store(0, std::memory_order_relaxed);
            query.for_each_chunk_parallel(context, [state](const auto& view) {
                const std::uint32_t base = state->completion_cursor.fetch_add(view.size(), std::memory_order_relaxed);
                state->chunk_base[view.archetype_index()][view.chunk_index()] = base;
                copy_chunk_into_snapshot(*state, view, base);
            });
            state->snapshot.finish_parallel(context.task_context(), context.job_label());
            stamp->tick = context.tick();
        });
}

void add_steer_system(ecs::World& world, ecs::Scheduler& scheduler, FlockingFrame& frame) {
    FlockingFrame* state = &frame;
    scheduler.add_system<Query<Write<Velocity>, Read<LogicalId>, Without<Dormant>>, Res<GridStamp>,
                         Res<flock::Settings>>(
        world, "steer", [state](SystemContext& context, auto& query, auto&, auto& settings) {
            const std::uint64_t seed = context.world().seed();
            const std::uint64_t tick = context.tick();
            query.for_each_chunk_parallel(context, [&](const auto& view) {
                const std::uint64_t chunk_seed = seed;
                const std::uint64_t chunk_tick = tick;
                const flock::Settings chunk_settings = *settings;
                const flock::Snapshot& snapshot = state->snapshot;
                const std::uint32_t base = state->chunk_base[view.archetype_index()][view.chunk_index()];
                const auto velocities = view.template write<Velocity>();
                const auto ids = view.template read<LogicalId>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    velocities[row] =
                        flock::steer(snapshot, base + row, ids[row].value, chunk_seed, chunk_tick, chunk_settings);
                }
            });
        });
}

void add_integrate_system(ecs::World& world, ecs::Scheduler& scheduler) {
    scheduler.add_system<Query<Write<Position>, Read<Velocity>, Without<Dormant>>>(
        world, "integrate", [](SystemContext& context, auto& query) {
            query.for_each_chunk_parallel(context, [](const auto& view) {
                const auto positions = view.template write<Position>();
                const auto velocities = view.template read<Velocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    flock::integrate(positions[row], velocities[row]);
                }
            });
        });
}

}

void register_flocking_types(ecs::World& world, const workloads::flock::Settings& settings) {
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<LogicalId>();
    world.register_component<Dormant>();
    world.insert_resource(settings);
    world.insert_resource(GridStamp{});
}

void create_flock(ecs::World& world, std::uint64_t seed, std::uint32_t count, const flock::Settings& settings,
                  std::uint32_t changed_chunk_percent) {
    for (std::uint32_t id = 0; id < count; ++id) {
        const flock::Spawn spawn = flock::make_boid(seed, id, settings);
        if (starts_dormant(id, changed_chunk_percent)) {
            world.create_with(spawn.position, spawn.velocity, spawn.id, Dormant{});
        } else {
            world.create_with(spawn.position, spawn.velocity, spawn.id);
        }
    }
}

void add_flocking_systems(ecs::World& world, ecs::Scheduler& scheduler, FlockingFrame& frame, core::MergeOrder order) {
    if (order == core::MergeOrder::canonical) {
        add_canonical_grid_system(world, scheduler, frame);
    } else {
        add_completion_grid_system(world, scheduler, frame);
    }
    add_steer_system(world, scheduler, frame);
    add_integrate_system(world, scheduler);
}

}
