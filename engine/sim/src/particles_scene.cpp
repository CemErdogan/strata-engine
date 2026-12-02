#include "strata/sim/particles_scene.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "strata/core/pcg32.h"
#include "strata/ecs/query.h"
#include "strata/ecs/read_view.h"
#include "strata/ecs/system_params.h"
#include "strata/sim/fixed_step_loop.h"

namespace strata::sim {
namespace {

struct Position {
    float x = 0.0F;
    float y = 0.0F;
};

struct Velocity {
    float x = 0.0F;
    float y = 0.0F;
};

struct Lifetime {
    std::uint32_t remaining_ticks = 0;
    std::uint32_t total_ticks = 0;
};

struct Tint {
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = 255;
};

struct Resting {};

struct Emitter {
    float x = 0.0F;
    float y = 0.0F;
    float launch_speed = 0.0F;
    std::uint32_t spawn_quota = 0;
    std::uint32_t spawned = 0;
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

struct ParticleSettings {
    float width = 1280.0F;
    float floor_y = 700.0F;
    float gravity = 520.0F;
    float drag_per_tick = 0.996F;
    float restitution = 0.55F;
    float bounce_jitter = 40.0F;
    float rest_speed_squared = 900.0F;
    std::uint32_t wake_chance_per_mille = 8;
    std::uint32_t lifetime_min_ticks = 180;
    std::uint32_t lifetime_max_ticks = 420;
};

struct ParticleCounters {
    std::uint64_t spawned = 0;
    std::uint64_t expired = 0;
    std::uint64_t settled = 0;
    std::uint64_t woken = 0;
};

constexpr float tick_seconds = 1.0F / static_cast<float>(ticks_per_second);
constexpr std::uint32_t emitter_count = 4;
constexpr std::uint32_t setup_stream = 0xffffU;
constexpr float particle_draw_radius = 3.0F;
constexpr float emitter_draw_half_size = 8.0F;

using ecs::Changed;
using ecs::Commands;
using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using ecs::With;
using ecs::Without;
using ecs::Write;

struct ParticleSpawn {
    Position position;
    Velocity velocity;
    Lifetime lifetime;
    Tint tint;
};

ParticleSpawn roll_particle(core::Pcg32& random, const Emitter& emitter, const ParticleSettings& settings) {
    ParticleSpawn spawn;
    spawn.position = Position{emitter.x + random.next_float_range(-6.0F, 6.0F),
                              emitter.y + random.next_float_range(-6.0F, 6.0F)};
    const float speed = emitter.launch_speed * random.next_float_range(0.6F, 1.0F);
    spawn.velocity = Velocity{random.next_float_range(-0.45F, 0.45F) * speed, -speed};
    const std::uint32_t lifetime_span = settings.lifetime_max_ticks - settings.lifetime_min_ticks + 1;
    const std::uint32_t lifetime = settings.lifetime_min_ticks + random.bounded(lifetime_span);
    spawn.lifetime = Lifetime{lifetime, lifetime};
    const std::uint8_t shade = static_cast<std::uint8_t>(random.bounded(48));
    spawn.tint = Tint{static_cast<std::uint8_t>(std::min(255, emitter.r + shade)),
                      static_cast<std::uint8_t>(std::min(255, emitter.g + shade)),
                      static_cast<std::uint8_t>(std::min(255, emitter.b + shade)), 255};
    return spawn;
}

void register_types(SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<Lifetime>();
    world.register_component<Tint>();
    world.register_component<Resting>();
    world.register_component<Emitter>();
    simulation.reflect<Position>("Position", {STRATA_FIELD(Position, x), STRATA_FIELD(Position, y)});
    simulation.reflect<Velocity>("Velocity", {STRATA_FIELD(Velocity, x), STRATA_FIELD(Velocity, y)});
    simulation.reflect<Lifetime>("Lifetime",
                                 {STRATA_FIELD(Lifetime, remaining_ticks), STRATA_FIELD(Lifetime, total_ticks)});
    simulation.reflect<Tint>("Tint", {STRATA_FIELD(Tint, r), STRATA_FIELD(Tint, g), STRATA_FIELD(Tint, b),
                                      STRATA_FIELD(Tint, a)});
    simulation.reflect<Resting>("Resting", {});
    simulation.reflect<Emitter>("Emitter", {STRATA_FIELD(Emitter, x), STRATA_FIELD(Emitter, y),
                                            STRATA_FIELD(Emitter, launch_speed), STRATA_FIELD(Emitter, spawn_quota),
                                            STRATA_FIELD(Emitter, spawned), STRATA_FIELD(Emitter, r),
                                            STRATA_FIELD(Emitter, g), STRATA_FIELD(Emitter, b),
                                            STRATA_FIELD(Emitter, a)});
}

ParticleSettings settings_from(const SceneConfig& config) {
    ParticleSettings settings;
    const std::vector<double>& values = config.parameters;
    if (values.size() > 0) {
        settings.gravity = static_cast<float>(values[0]);
    }
    if (values.size() > 1) {
        settings.restitution = static_cast<float>(values[1]);
    }
    if (values.size() > 2) {
        settings.wake_chance_per_mille = static_cast<std::uint32_t>(values[2]);
    }
    return settings;
}

void create_emitters(ecs::World& world, std::uint32_t spawn_per_tick) {
    const ParticleSettings& settings = *world.resource<ParticleSettings>();
    core::Pcg32 random = world.random_stream(setup_stream, std::uint64_t{0});
    for (std::uint32_t index = 0; index < emitter_count; ++index) {
        Emitter emitter;
        const float lane = settings.width / static_cast<float>(emitter_count);
        emitter.x = lane * (static_cast<float>(index) + random.next_float_range(0.3F, 0.7F));
        emitter.y = settings.floor_y - random.next_float_range(20.0F, 120.0F);
        emitter.launch_speed = random.next_float_range(380.0F, 560.0F);
        emitter.spawn_quota = spawn_per_tick / emitter_count + (index < spawn_per_tick % emitter_count ? 1U : 0U);
        emitter.r = static_cast<std::uint8_t>(80 + random.bounded(176));
        emitter.g = static_cast<std::uint8_t>(80 + random.bounded(176));
        emitter.b = static_cast<std::uint8_t>(80 + random.bounded(176));
        world.create_with(emitter);
    }
}

void create_initial_particles(ecs::World& world, std::uint32_t count) {
    const ParticleSettings& settings = *world.resource<ParticleSettings>();
    std::vector<Emitter> emitters;
    Query<Read<Emitter>> query(world);
    query.for_each_chunk(world, [&emitters](const auto& view) {
        for (const Emitter& emitter : view.template read<Emitter>()) {
            emitters.push_back(emitter);
        }
    });
    for (std::uint32_t ordinal = 0; ordinal < count; ++ordinal) {
        core::Pcg32 random = world.random_stream(setup_stream, std::uint64_t{ordinal} + 1);
        ParticleSpawn spawn = roll_particle(random, emitters[ordinal % emitters.size()], settings);
        spawn.position.x = random.next_float_range(0.0F, settings.width);
        spawn.position.y = random.next_float_range(0.0F, settings.floor_y);
        spawn.lifetime.remaining_ticks = 1 + random.bounded(spawn.lifetime.total_ticks);
        world.create_with(spawn.position, spawn.velocity, spawn.lifetime, spawn.tint);
    }
}

void add_spawn_system(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<Emitter>>, Res<ParticleSettings>, ResMut<ParticleCounters>, Commands>(
        simulation.world(), "spawn",
        [](SystemContext& context, auto& emitters, auto& settings, auto& counters, Commands& commands) {
            counters->spawned += emitters.reduce_chunks(context, std::uint64_t{0}, [&](const auto& view) {
                const auto all = view.template write<Emitter>();
                std::uint64_t spawned = 0;
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    Emitter& emitter = all[row];
                    core::Pcg32 random = context.random(view.entity(row));
                    ecs::CommandBuffer::Recorder recorder = commands.at(view, row);
                    for (std::uint32_t count = 0; count < emitter.spawn_quota; ++count) {
                        const ParticleSpawn spawn = roll_particle(random, emitter, *settings);
                        recorder.create(spawn.position, spawn.velocity, spawn.lifetime, spawn.tint);
                    }
                    emitter.spawned += emitter.spawn_quota;
                    spawned += emitter.spawn_quota;
                }
                return spawned;
            }, std::plus<>{});
        });
}

void add_motion_systems(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<Velocity>, Without<Resting>>, Res<ParticleSettings>>(
        simulation.world(), "apply_forces", [](SystemContext& context, auto& query, auto& settings) {
            const float gravity_step = settings->gravity * tick_seconds;
            const float drag = settings->drag_per_tick;
            query.for_each_chunk_parallel(context, [gravity_step, drag](const auto& view) {
                for (Velocity& velocity : view.template write<Velocity>()) {
                    velocity.x *= drag;
                    velocity.y = (velocity.y + gravity_step) * drag;
                }
            });
        });
    simulation.scheduler().add_system<Query<Write<Position>, Write<Velocity>, Without<Resting>>, Res<ParticleSettings>>(
        simulation.world(), "integrate", [](SystemContext& context, auto& query, auto& settings) {
            query.for_each_chunk_parallel(context, [&](const auto& view) {
                const auto positions = view.template write<Position>();
                const auto velocities = view.template write<Velocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    Position& position = positions[row];
                    Velocity& velocity = velocities[row];
                    position.x += velocity.x * tick_seconds;
                    position.y += velocity.y * tick_seconds;
                    if (position.x < 0.0F || position.x > settings->width) {
                        position.x = std::clamp(position.x, 0.0F, settings->width);
                        velocity.x = -velocity.x;
                    }
                    if (position.y > settings->floor_y) {
                        position.y = settings->floor_y;
                        core::Pcg32 random = context.random(view.entity(row));
                        velocity.y = -velocity.y * settings->restitution;
                        velocity.x = velocity.x * settings->restitution +
                                     random.next_float_range(-settings->bounce_jitter, settings->bounce_jitter);
                    }
                }
            });
        });
}

void add_rest_systems(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Read<Position>, Read<Velocity>, Without<Resting>>, Res<ParticleSettings>,
                                      ResMut<ParticleCounters>, Commands>(
        simulation.world(), "settle",
        [](SystemContext& context, auto& query, auto& settings, auto& counters, Commands& commands) {
            counters->settled += query.reduce_chunks(context, std::uint64_t{0}, [&](const auto& view) {
                const auto positions = view.template read<Position>();
                const auto velocities = view.template read<Velocity>();
                std::uint64_t settled = 0;
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const Velocity& velocity = velocities[row];
                    const float speed_squared = velocity.x * velocity.x + velocity.y * velocity.y;
                    if (positions[row].y >= settings->floor_y - 0.5F && speed_squared < settings->rest_speed_squared) {
                        commands.at(view, row).add(view.entity(row), Resting{});
                        ++settled;
                    }
                }
                return settled;
            }, std::plus<>{});
        });
    simulation.scheduler().add_system<Query<Read<Position>, With<Resting>>, Res<ParticleSettings>,
                                      ResMut<ParticleCounters>, Commands>(
        simulation.world(), "wake",
        [](SystemContext& context, auto& query, auto& settings, auto& counters, Commands& commands) {
            counters->woken += query.reduce_chunks(context, std::uint64_t{0}, [&](const auto& view) {
                std::uint64_t woken = 0;
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    core::Pcg32 random = context.random(view.entity(row));
                    if (random.bounded(1000) >= settings->wake_chance_per_mille) {
                        continue;
                    }
                    const Velocity kick{random.next_float_range(-120.0F, 120.0F), -random.next_float_range(200.0F, 420.0F)};
                    ecs::CommandBuffer::Recorder recorder = commands.at(view, row);
                    recorder.remove<Resting>(view.entity(row));
                    recorder.add(view.entity(row), kick);
                    ++woken;
                }
                return woken;
            }, std::plus<>{});
        });
}

void add_lifetime_systems(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<Lifetime>>, ResMut<ParticleCounters>, Commands>(
        simulation.world(), "age", [](SystemContext& context, auto& query, auto& counters, Commands& commands) {
            counters->expired += query.reduce_chunks(context, std::uint64_t{0}, [&](const auto& view) {
                const auto lifetimes = view.template write<Lifetime>();
                std::uint64_t expired = 0;
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    Lifetime& lifetime = lifetimes[row];
                    if (lifetime.remaining_ticks > 0) {
                        --lifetime.remaining_ticks;
                    }
                    if (lifetime.remaining_ticks == 0) {
                        commands.at(view, row).destroy(view.entity(row));
                        ++expired;
                    }
                }
                return expired;
            }, std::plus<>{});
        });
    simulation.scheduler().add_system<Query<Read<Lifetime>, Write<Tint>, Changed<Lifetime>>>(
        simulation.world(), "fade", [](SystemContext& context, auto& query) {
            query.for_each_chunk_parallel(context, [](const auto& view) {
                const auto lifetimes = view.template read<Lifetime>();
                const auto tints = view.template write<Tint>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const Lifetime& lifetime = lifetimes[row];
                    const std::uint32_t total = std::max(lifetime.total_ticks, 1U);
                    tints[row].a = static_cast<std::uint8_t>((255U * lifetime.remaining_ticks) / total);
                }
            });
        });
}

}

void setup_particles_scene(SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    register_types(simulation);
    const ParticleSettings settings = settings_from(simulation.config());
    world.insert_resource(settings);
    world.insert_resource(ParticleCounters{});
    const std::uint32_t target = simulation.config().entity_count;
    const std::uint32_t mean_lifetime = (settings.lifetime_min_ticks + settings.lifetime_max_ticks) / 2;
    const std::uint32_t spawn_per_tick = std::max(1U, target / mean_lifetime);
    create_emitters(world, spawn_per_tick);
    create_initial_particles(world, target);
    add_spawn_system(simulation);
    add_motion_systems(simulation);
    add_rest_systems(simulation);
    add_lifetime_systems(simulation);
}

void collect_particles_draw_list(const SceneSimulation& simulation, DrawList& out) {
    const ecs::World& world = simulation.world();
    const std::size_t archetype_count = world.archetype_count();
    for (std::size_t index = 0; index < archetype_count; ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto positions = ecs::read_column<Position>(world, archetype, chunk);
            const auto tints = ecs::read_column<Tint>(world, archetype, chunk);
            if (positions.empty() || tints.empty()) {
                continue;
            }
            const auto entities = archetype.entities(chunk);
            for (std::size_t row = 0; row < positions.size(); ++row) {
                out.items.push_back(DrawItem{positions[row].x, positions[row].y, particle_draw_radius,
                                             Color8{tints[row].r, tints[row].g, tints[row].b, tints[row].a},
                                             ShapeKind::circle, entities[row]});
            }
        }
    }
    for (std::size_t index = 0; index < archetype_count; ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto emitters = ecs::read_column<Emitter>(world, archetype, chunk);
            const auto entities = archetype.entities(chunk);
            for (std::size_t row = 0; row < emitters.size(); ++row) {
                out.items.push_back(DrawItem{emitters[row].x, emitters[row].y, emitter_draw_half_size,
                                             Color8{emitters[row].r, emitters[row].g, emitters[row].b, 255},
                                             ShapeKind::rectangle, entities[row]});
            }
        }
    }
}

}
