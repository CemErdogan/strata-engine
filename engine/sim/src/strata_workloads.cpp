#include "strata/sim/strata_workloads.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

#include "strata/core/chunk_allocator.h"
#include "strata/ecs/query.h"
#include "strata/ecs/read_view.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/system_params.h"
#include "strata/ecs/world.h"
#include "strata/sim/churn_kernels.h"
#include "strata/sim/flock_kernels.h"
#include "strata/sim/flocking_systems.h"
#include "strata/sim/particle_kernels.h"
#include "strata/sim/physics_layouts.h"
#include "strata/sim/physics_systems.h"
#include "strata/sim/workload_components.h"

namespace strata::sim {
namespace {

using namespace workloads;
using ecs::Commands;
using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using ecs::With;
using ecs::Without;
using ecs::Write;

class StrataWorkload : public Workload {
public:
    StrataWorkload(WorkloadId id, const WorkloadConfig& config) : id_(id), config_(config), world_(config.seed) {}

    void step() override { scheduler_.run(world_, config_.pool); }
    std::uint64_t tick() const noexcept override { return world_.tick(); }
    std::size_t entity_count() const override { return world_.entity_count(); }
    const WorkloadConfig& config() const noexcept override { return config_; }
    WorkloadId id() const noexcept override { return id_; }
    Architecture architecture() const noexcept override { return Architecture::strata; }
    const ecs::Scheduler* schedule_source() const noexcept override { return &scheduler_; }
    SnapshotTarget snapshot_target() noexcept override { return SnapshotTarget{&world_, &scheduler_}; }

    void export_positions(std::vector<LogicalPosition>& out) const override {
        out.clear();
        out.reserve(world_.entity_count());
        for (std::size_t index = 0; index < world_.archetype_count(); ++index) {
            const ecs::Archetype& archetype = world_.archetype(index);
            for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
                const auto positions = ecs::read_column<Position>(world_, archetype, chunk);
                const auto ids = ecs::read_column<LogicalId>(world_, archetype, chunk);
                for (std::size_t row = 0; row < positions.size(); ++row) {
                    out.push_back(LogicalPosition{ids[row].value, positions[row].x, positions[row].y});
                }
            }
        }
        std::sort(out.begin(), out.end(), [](const LogicalPosition& left, const LogicalPosition& right) {
            return left.logical_id < right.logical_id;
        });
    }

    StorageStats storage_stats() const override {
        StorageStats stats;
        std::size_t slots = 0;
        for (std::size_t index = 0; index < world_.archetype_count(); ++index) {
            const ecs::ArchetypeStats archetype = world_.archetype_stats(index);
            if (archetype.entity_count == 0) {
                continue;
            }
            stats.entities += archetype.entity_count;
            stats.payload_bytes += archetype.entity_count * archetype.bytes_per_entity;
            slots += static_cast<std::size_t>(archetype.chunk_count) * archetype.chunk_capacity;
            ++stats.container_count;
        }
        stats.reserved_bytes = world_.chunk_allocator().live_chunks() * core::chunk_size_bytes;
        stats.fill_ratio = slots == 0 ? 0.0 : static_cast<double>(stats.entities) / static_cast<double>(slots);
        return stats;
    }

protected:
    WorkloadId id_;
    WorkloadConfig config_;
    ecs::World world_;
    ecs::Scheduler scheduler_;
};

class StrataParticles final : public StrataWorkload {
public:
    explicit StrataParticles(const WorkloadConfig& config) : StrataWorkload(WorkloadId::w2_particles, config) {
        world_.register_component<Position>();
        world_.register_component<Velocity>();
        world_.register_component<LogicalId>();
        world_.register_component<Drag>();
        world_.register_component<Spin>();
        world_.register_component<Heat>();
        world_.register_component<Dormant>();
        const particles::Settings settings;
        world_.insert_resource(settings);
        for (std::uint32_t id = 0; id < config.entity_count; ++id) {
            const particles::Spawn spawn = particles::make_particle(config.seed, id, settings);
            if (starts_dormant(id, config.changed_chunk_percent)) {
                world_.create_with(spawn.position, spawn.velocity, spawn.id, spawn.drag, spawn.spin, spawn.heat,
                                   Dormant{});
            } else {
                world_.create_with(spawn.position, spawn.velocity, spawn.id, spawn.drag, spawn.spin, spawn.heat);
            }
        }
        if (config.iteration == Iteration::fused) {
            add_fused_system();
        } else {
            add_split_systems();
        }
    }

private:
    void add_fused_system() {
        scheduler_.add_system<Query<Write<Position>, Write<Velocity>, Read<LogicalId>, Read<Drag>, Write<Spin>,
                                    Write<Heat>, Without<Dormant>>,
                              Res<particles::Settings>>(
            world_, "particles", [](SystemContext& context, auto& query, auto& settings) {
                const std::uint64_t seed = context.world().seed();
                const std::uint64_t tick = context.tick();
                query.for_each_chunk_parallel(context, [&](const auto& view) {
                    const std::uint64_t chunk_seed = seed;
                    const std::uint64_t chunk_tick = tick;
                    const particles::Settings chunk_settings = *settings;
                    const auto positions = view.template write<Position>();
                    const auto velocities = view.template write<Velocity>();
                    const auto ids = view.template read<LogicalId>();
                    const auto drags = view.template read<Drag>();
                    const auto spins = view.template write<Spin>();
                    const auto heats = view.template write<Heat>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        particles::accelerate(velocities[row], drags[row], chunk_settings);
                        particles::integrate(positions[row], velocities[row], ids[row], chunk_seed, chunk_tick,
                                             chunk_settings);
                        particles::spin(spins[row]);
                        particles::heat(heats[row], velocities[row]);
                    }
                });
            });
    }

    void add_split_systems() {
        scheduler_.add_system<Query<Write<Velocity>, Read<Drag>, Without<Dormant>>, Res<particles::Settings>>(
            world_, "accelerate", [](SystemContext& context, auto& query, auto& settings) {
                query.for_each_chunk_parallel(context, [&settings](const auto& view) {
                    const particles::Settings chunk_settings = *settings;
                    const auto velocities = view.template write<Velocity>();
                    const auto drags = view.template read<Drag>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        particles::accelerate(velocities[row], drags[row], chunk_settings);
                    }
                });
            });
        scheduler_.add_system<Query<Write<Position>, Write<Velocity>, Read<LogicalId>, Without<Dormant>>,
                              Res<particles::Settings>>(
            world_, "integrate", [](SystemContext& context, auto& query, auto& settings) {
                const std::uint64_t seed = context.world().seed();
                const std::uint64_t tick = context.tick();
                query.for_each_chunk_parallel(context, [&](const auto& view) {
                    const std::uint64_t chunk_seed = seed;
                    const std::uint64_t chunk_tick = tick;
                    const particles::Settings chunk_settings = *settings;
                    const auto positions = view.template write<Position>();
                    const auto velocities = view.template write<Velocity>();
                    const auto ids = view.template read<LogicalId>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        particles::integrate(positions[row], velocities[row], ids[row], chunk_seed, chunk_tick,
                                             chunk_settings);
                    }
                });
            });
        scheduler_.add_system<Query<Write<Spin>, Without<Dormant>>>(world_, "spin", [](SystemContext& context, auto& query) {
            query.for_each_chunk_parallel(context, [](const auto& view) {
                for (Spin& spin : view.template write<Spin>()) {
                    particles::spin(spin);
                }
            });
        });
        scheduler_.add_system<Query<Write<Heat>, Read<Velocity>, Without<Dormant>>>(
            world_, "heat", [](SystemContext& context, auto& query) {
                query.for_each_chunk_parallel(context, [](const auto& view) {
                    const auto heats = view.template write<Heat>();
                    const auto velocities = view.template read<Velocity>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        particles::heat(heats[row], velocities[row]);
                    }
                });
            });
    }
};

class StrataFlocking final : public StrataWorkload {
public:
    explicit StrataFlocking(const WorkloadConfig& config)
        : StrataWorkload(WorkloadId::w1_flocking, config),
          settings_(flock::make_benchmark_settings(config.entity_count)),
          frame_(settings_) {
        register_flocking_types(world_, settings_);
        create_flock(world_, config.seed, config.entity_count, settings_, config.changed_chunk_percent);
        add_flocking_systems(world_, scheduler_, frame_);
    }

    std::optional<std::uint32_t> neighbour_grid_range_count() const noexcept override {
        return frame_.snapshot.grid().range_count();
    }

private:
    flock::Settings settings_;
    FlockingFrame frame_;
};

class StrataPile final : public StrataWorkload {
public:
    explicit StrataPile(const WorkloadConfig& config)
        : StrataWorkload(WorkloadId::w3_pile, config),
          layout_(physics::make_pile_layout(config.seed, config.entity_count, config.changed_chunk_percent)),
          workspace_(layout_.settings) {
        register_physics_types(world_, layout_.settings);
        create_physics_bodies(world_, layout_);
        add_physics_systems(world_, scheduler_, workspace_);
        layout_.bodies.clear();
        layout_.bodies.shrink_to_fit();
    }

private:
    physics::PhysicsLayout layout_;
    PhysicsWorkspace workspace_;
};

class StrataChurn final : public StrataWorkload {
public:
    explicit StrataChurn(const WorkloadConfig& config) : StrataWorkload(WorkloadId::w4_churn, config) {
        world_.register_component<Position>();
        world_.register_component<Velocity>();
        world_.register_component<Lifetime>();
        world_.register_component<LogicalId>();
        world_.register_component<Burning>();
        world_.register_component<Marked>();
        world_.register_component<Dormant>();
        churn::Settings settings = churn::make_settings(config.entity_count);
        settings.spawn_per_tick = settings.spawn_per_tick * config.changed_chunk_percent / all_chunks_changed_percent;
        world_.insert_resource(settings);
        world_.insert_resource(ChurnCounters{config.entity_count});
        for (std::uint32_t id = 0; id < config.entity_count; ++id) {
            const churn::Spawn spawn = churn::make_initial(config.seed, id, settings);
            if (starts_dormant(id, config.changed_chunk_percent)) {
                world_.create_with(spawn.position, spawn.velocity, spawn.lifetime, spawn.id, Dormant{});
            } else {
                world_.create_with(spawn.position, spawn.velocity, spawn.lifetime, spawn.id);
            }
        }
        add_lifecycle_systems();
        add_state_systems();
        add_motion_systems();
        add_spawn_system();
    }

private:
    void add_lifecycle_systems() {
        scheduler_.add_system<Query<Write<Lifetime>, Without<Dormant>>, Commands>(
            world_, "age", [](SystemContext& context, auto& query, Commands& commands) {
                query.for_each_chunk_parallel(context, [&commands](const auto& view) {
                    const auto lifetimes = view.template write<Lifetime>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (churn::age(lifetimes[row])) {
                            commands.at(view, row).destroy(view.entity(row));
                        }
                    }
                });
            });
    }

    void add_state_systems() {
        scheduler_.add_system<Query<Read<LogicalId>, Without<Burning>, Without<Dormant>>, Res<churn::Settings>, Commands>(
            world_, "ignite", [](SystemContext& context, auto& query, auto& settings, Commands& commands) {
                const std::uint64_t seed = context.world().seed();
                const std::uint64_t tick = context.tick();
                query.for_each_chunk_parallel(context, [&](const auto& view) {
                    const std::uint64_t chunk_seed = seed;
                    const std::uint64_t chunk_tick = tick;
                    const churn::Settings chunk_settings = *settings;
                    const auto ids = view.template read<LogicalId>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (const auto burning = churn::roll_ignite(chunk_seed, chunk_tick, ids[row], chunk_settings)) {
                            commands.at(view, row).add(view.entity(row), *burning);
                        }
                    }
                });
            });
        scheduler_.add_system<Query<Write<Velocity>, Write<Burning>, Without<Dormant>>, Res<churn::Settings>, Commands>(
            world_, "burn", [](SystemContext& context, auto& query, auto& settings, Commands& commands) {
                query.for_each_chunk_parallel(context, [&](const auto& view) {
                    const churn::Settings chunk_settings = *settings;
                    const auto velocities = view.template write<Velocity>();
                    const auto burnings = view.template write<Burning>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (churn::burn(velocities[row], burnings[row], chunk_settings)) {
                            commands.at(view, row).template remove<Burning>(view.entity(row));
                        }
                    }
                });
            });
        scheduler_.add_system<Query<Read<LogicalId>, Without<Marked>, Without<Dormant>>, Res<churn::Settings>, Commands>(
            world_, "mark", [](SystemContext& context, auto& query, auto& settings, Commands& commands) {
                const std::uint64_t seed = context.world().seed();
                const std::uint64_t tick = context.tick();
                query.for_each_chunk_parallel(context, [&](const auto& view) {
                    const std::uint64_t chunk_seed = seed;
                    const std::uint64_t chunk_tick = tick;
                    const churn::Settings chunk_settings = *settings;
                    const auto ids = view.template read<LogicalId>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (churn::roll_mark(chunk_seed, chunk_tick, ids[row], chunk_settings)) {
                            commands.at(view, row).add(view.entity(row), Marked{});
                        }
                    }
                });
            });
        scheduler_.add_system<Query<Read<LogicalId>, With<Marked>, Without<Dormant>>, Res<churn::Settings>, Commands>(
            world_, "unmark", [](SystemContext& context, auto& query, auto& settings, Commands& commands) {
                const std::uint64_t seed = context.world().seed();
                const std::uint64_t tick = context.tick();
                query.for_each_chunk_parallel(context, [&](const auto& view) {
                    const std::uint64_t chunk_seed = seed;
                    const std::uint64_t chunk_tick = tick;
                    const churn::Settings chunk_settings = *settings;
                    const auto ids = view.template read<LogicalId>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (churn::roll_unmark(chunk_seed, chunk_tick, ids[row], chunk_settings)) {
                            commands.at(view, row).template remove<Marked>(view.entity(row));
                        }
                    }
                });
            });
    }

    void add_motion_systems() {
        scheduler_.add_system<Query<Write<Position>, Write<Velocity>, Without<Dormant>>, Res<churn::Settings>>(
            world_, "move", [](SystemContext& context, auto& query, auto& settings) {
                query.for_each_chunk_parallel(context, [&settings](const auto& view) {
                    const churn::Settings chunk_settings = *settings;
                    const auto positions = view.template write<Position>();
                    const auto velocities = view.template write<Velocity>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        churn::move(positions[row], velocities[row], chunk_settings);
                    }
                });
            });
        scheduler_.add_system<Query<Write<Position>, Read<Velocity>, With<Marked>, Without<Dormant>>, Res<churn::Settings>>(
            world_, "drift", [](SystemContext& context, auto& query, auto& settings) {
                query.for_each_chunk_parallel(context, [&settings](const auto& view) {
                    const churn::Settings chunk_settings = *settings;
                    const auto positions = view.template write<Position>();
                    const auto velocities = view.template read<Velocity>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        churn::drift(positions[row], velocities[row], chunk_settings);
                    }
                });
            });
    }

    void add_spawn_system() {
        scheduler_.add_system<ResMut<ChurnCounters>, Res<churn::Settings>, Commands>(
            world_, "spawn", [](SystemContext& context, auto& counters, auto& settings, Commands& commands) {
                const std::uint64_t seed = context.world().seed();
                const std::uint64_t tick = context.tick();
                ecs::CommandBuffer::Recorder recorder = commands.outside_iteration();
                for (std::uint32_t count = 0; count < settings->spawn_per_tick; ++count) {
                    const std::uint32_t logical_id = counters->next_logical_id++;
                    const churn::Spawn spawn = churn::make_spawn(seed, tick, logical_id, *settings);
                    recorder.create(spawn.position, spawn.velocity, spawn.lifetime, spawn.id);
                }
            });
    }
};

}

std::unique_ptr<Workload> make_strata_workload(WorkloadId id, const WorkloadConfig& config) {
    if (!iteration_supported(Architecture::strata, id, config.iteration)) {
        return nullptr;
    }
    switch (id) {
    case WorkloadId::w1_flocking:
        return std::make_unique<StrataFlocking>(config);
    case WorkloadId::w2_particles:
        return std::make_unique<StrataParticles>(config);
    case WorkloadId::w3_pile:
        return std::make_unique<StrataPile>(config);
    case WorkloadId::w4_churn:
        return std::make_unique<StrataChurn>(config);
    }
    return nullptr;
}

}
