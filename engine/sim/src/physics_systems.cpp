#include "strata/sim/physics_systems.h"

#include <cstddef>

#include "strata/ecs/query.h"
#include "strata/ecs/system_params.h"
#include "strata/sim/physics_kernels.h"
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
using physics::Body;
using physics::BodyStamp;
using physics::ContactCache;
using physics::ContactStamp;
using physics::Settings;
using physics::SolveStamp;

using DynamicQuery = Query<Read<Position>, Read<Velocity>, Read<Body>, Read<LogicalId>, Read<ContactCache>>;
using StaticQuery = Query<Read<Position>, Read<Body>, Read<LogicalId>, Without<Velocity>>;

template <bool assign_prefix_bases>
std::uint32_t size_dynamic_bases(PhysicsWorkspace& workspace, const ecs::World& world,
                                 const std::vector<ecs::QueryChunk>& chunks) {
    workspace.dynamic_base.assign(world.archetype_count(), std::vector<std::uint32_t>{});
    std::uint32_t total = 0;
    for (const ecs::QueryChunk& chunk : chunks) {
        std::vector<std::uint32_t>& bases = workspace.dynamic_base[chunk.archetype];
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
void copy_dynamic_chunk(PhysicsWorkspace& workspace, const View& view, std::uint32_t base, const Settings& settings) {
    const auto positions = view.template read<Position>();
    const auto velocities = view.template read<Velocity>();
    const auto bodies = view.template read<Body>();
    const auto ids = view.template read<LogicalId>();
    const auto caches = view.template read<ContactCache>();
    for (std::uint32_t row = 0; row < view.size(); ++row) {
        workspace.frame.set_body(base + row,
                                 physics::make_solver_body(positions[row], velocities[row], bodies[row], ids[row], settings),
                                 caches[row]);
    }
}

std::uint32_t count_static_bodies(StaticQuery& query, const ecs::World& world) {
    std::uint32_t total = 0;
    for (const ecs::QueryChunk& chunk : query.chunks(world)) {
        total += world.archetype(chunk.archetype).chunk_size(chunk.chunk);
    }
    return total;
}

void copy_static_bodies(SystemContext& context, StaticQuery& query, PhysicsWorkspace& workspace, std::uint32_t first) {
    std::uint32_t slot = first;
    query.for_each_chunk(context, [&](const auto& view) {
        const auto positions = view.template read<Position>();
        const auto bodies = view.template read<Body>();
        const auto ids = view.template read<LogicalId>();
        for (std::uint32_t row = 0; row < view.size(); ++row) {
            workspace.frame.set_static_body(slot++, physics::make_static_solver_body(positions[row], bodies[row], ids[row]));
        }
    });
}

void add_gather_system(ecs::World& world, ecs::Scheduler& scheduler, PhysicsWorkspace& workspace,
                       core::MergeOrder order) {
    PhysicsWorkspace* state = &workspace;
    scheduler.add_system<DynamicQuery, StaticQuery, Res<Settings>, ResMut<BodyStamp>>(
        world, "body_gather",
        [state, order](SystemContext& context, auto& dynamic, auto& statics, auto& settings, auto& stamp) {
            const std::vector<ecs::QueryChunk> chunks = dynamic.chunks(context.world());
            const bool canonical = order == core::MergeOrder::canonical;
            const std::uint32_t dynamic_count = canonical ? size_dynamic_bases<true>(*state, context.world(), chunks)
                                                          : size_dynamic_bases<false>(*state, context.world(), chunks);
            const std::uint32_t static_count = count_static_bodies(statics, context.world());
            state->frame.resize(static_cast<std::size_t>(dynamic_count) + static_count);
            state->completion_cursor.store(0, std::memory_order_relaxed);
            dynamic.for_each_chunk_parallel(context, [state, canonical, &settings](const auto& view) {
                const Settings chunk_settings = *settings;
                std::uint32_t base = 0;
                if (canonical) {
                    base = state->dynamic_base[view.archetype_index()][view.chunk_index()];
                } else {
                    base = state->completion_cursor.fetch_add(view.size(), std::memory_order_relaxed);
                    state->dynamic_base[view.archetype_index()][view.chunk_index()] = base;
                }
                copy_dynamic_chunk(*state, view, base, chunk_settings);
            });
            copy_static_bodies(context, statics, *state, dynamic_count);
            state->frame.finish_bodies();
            state->frame.build_grid_parallel(context.task_context(), context.job_label());
            stamp->tick = context.tick();
        });
}

void add_contact_system(ecs::World& world, ecs::Scheduler& scheduler, PhysicsWorkspace& workspace,
                        core::MergeOrder order, core::ContactOrder contact_order) {
    PhysicsWorkspace* state = &workspace;
    scheduler.add_system<Res<BodyStamp>, ResMut<ContactStamp>>(
        world, "contacts", [state, order, contact_order](SystemContext& context, auto&, auto& stamp) {
            state->frame.find_contacts_parallel(context.task_context(), order, contact_order, context.job_label());
            state->frame.order_contacts(order, contact_order);
            stamp->tick = context.tick();
        });
}

void add_solve_system(ecs::World& world, ecs::Scheduler& scheduler, PhysicsWorkspace& workspace) {
    PhysicsWorkspace* state = &workspace;
    scheduler.add_system<Res<ContactStamp>, Res<Settings>, ResMut<SolveStamp>>(
        world, "solve", [state](SystemContext& context, auto&, auto& settings, auto& stamp) {
            state->frame.solve(*settings);
            stamp->tick = context.tick();
        });
}

void add_integrate_system(ecs::World& world, ecs::Scheduler& scheduler, PhysicsWorkspace& workspace) {
    PhysicsWorkspace* state = &workspace;
    scheduler.add_system<Query<Write<Position>, Write<Velocity>, Write<ContactCache>, Read<Body>, Read<LogicalId>>,
                          Res<SolveStamp>>(
        world, "body_integrate", [state](SystemContext& context, auto& query, auto&) {
            query.for_each_chunk_parallel(context, [state](const auto& view) {
                const physics::PhysicsFrame& frame = state->frame;
                const std::uint32_t base = state->dynamic_base[view.archetype_index()][view.chunk_index()];
                const auto positions = view.template write<Position>();
                const auto velocities = view.template write<Velocity>();
                const auto caches = view.template write<ContactCache>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const std::uint32_t slot = base + row;
                    physics::store_body_state(positions[row], velocities[row], frame.body(slot));
                    caches[row] = frame.solved_cache(slot);
                }
            });
        });
}

}

void register_physics_types(ecs::World& world, const physics::Settings& settings) {
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<LogicalId>();
    world.register_component<Body>();
    world.register_component<ContactCache>();
    world.insert_resource(settings);
    world.insert_resource(BodyStamp{});
    world.insert_resource(ContactStamp{});
    world.insert_resource(SolveStamp{});
}

void create_physics_bodies(ecs::World& world, const physics::PhysicsLayout& layout) {
    for (const physics::BodySpec& spec : layout.bodies) {
        if (spec.is_static) {
            world.create_with(spec.position, spec.body, spec.id);
        } else {
            world.create_with(spec.position, spec.velocity, spec.body, spec.id, ContactCache{});
        }
    }
}

void add_physics_systems(ecs::World& world, ecs::Scheduler& scheduler, PhysicsWorkspace& workspace,
                         core::MergeOrder order, core::ContactOrder contact_order) {
    add_gather_system(world, scheduler, workspace, order);
    add_contact_system(world, scheduler, workspace, order, contact_order);
    add_solve_system(world, scheduler, workspace);
    add_integrate_system(world, scheduler, workspace);
}

}
