#include "strata/sim/arena_scene.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "strata/core/angle.h"
#include "strata/core/assertion.h"
#include "strata/core/integer_mix.h"
#include "strata/core/math_functions.h"
#include "strata/core/pcg32.h"
#include "strata/ecs/query.h"
#include "strata/ecs/read_view.h"
#include "strata/ecs/system_params.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/palette.h"

namespace strata::sim::arena {
namespace {

struct ArenaControl {
    std::uint64_t bits = 0;
};

struct ArenaAvatar {
    std::uint32_t player = 0;
    std::uint32_t cooldown = 0;
    std::uint32_t stun = 0;
    std::uint32_t hits_taken = 0;
    std::uint32_t shots_fired = 0;
    float aim = 0.0F;
};

struct ArenaPosition {
    float x = 0.0F;
    float y = 0.0F;
};

struct ArenaVelocity {
    float x = 0.0F;
    float y = 0.0F;
};

struct ArenaProjectile {
    std::uint32_t owner = 0;
    std::uint32_t ttl = 0;
};

struct ArenaSettings {
    std::uint64_t script_seed = 0;
    float width = default_extent.width;
    float height = default_extent.height;
    float avatar_speed = 150.0F;
    float avatar_radius = 14.0F;
    float projectile_speed = 360.0F;
    float projectile_radius = 4.0F;
    float knockback_speed = 260.0F;
    float knockback_damping = 0.88F;
    std::uint32_t projectile_ttl = 90;
    std::uint32_t fire_cooldown = 15;
    std::uint32_t stun_ticks = 18;
    std::uint32_t autopilot = 1;
};

struct ArenaScore {
    std::array<std::uint32_t, player_count> hits{};
};

struct HitTally {
    std::array<std::uint32_t, player_count> taken{};
};

constexpr float tick_seconds = 1.0F / static_cast<float>(ticks_per_second);
constexpr float diagonal_scale = 0.70710678F;
constexpr float aim_units_to_radians = core::tau / 65536.0F;
constexpr std::uint64_t varied_segment_ticks = 10;
constexpr std::uint32_t script_stream = 0xa2e7U;
constexpr std::uint64_t floor_revision = 0xa2e7f10055ULL;
constexpr float wall_thickness = 12.0F;
constexpr float centre_line_width = 1.4F;
constexpr float body_ratio = 0.8F;
constexpr float core_fraction = 0.46F;
constexpr float nose_gap = 7.0F;
constexpr float round_nose_gap = 1.0F;
constexpr float nose_half = 6.0F;
constexpr float projectile_half_length = 7.0F;
constexpr float projectile_width_ratio = 0.42F;
constexpr Color8 wall_color = palette::structure_dark;
constexpr Color8 floor_color = palette::floor;
constexpr Color8 centre_line_color = palette::structure_dark;
constexpr Color8 struck_color = palette::alert;
constexpr std::array<Color8, player_count> player_colors = {palette::accent_one, palette::accent_two};

using ecs::Commands;
using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using ecs::Write;

void register_types(SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const ecs::ComponentId control_id = world.register_component<ArenaControl>();
    STRATA_ASSERT_MSG(control_id == 0, "the arena control component must be the first registered component");
    world.register_component<ArenaAvatar>();
    world.register_component<ArenaPosition>();
    world.register_component<ArenaVelocity>();
    world.register_component<ArenaProjectile>();
    simulation.reflect<ArenaControl>("Control", {STRATA_FIELD(ArenaControl, bits)});
    simulation.reflect<ArenaAvatar>("Avatar", {STRATA_FIELD(ArenaAvatar, player), STRATA_FIELD(ArenaAvatar, cooldown),
                                               STRATA_FIELD(ArenaAvatar, stun), STRATA_FIELD(ArenaAvatar, hits_taken),
                                               STRATA_FIELD(ArenaAvatar, shots_fired), STRATA_FIELD(ArenaAvatar, aim)});
    simulation.reflect<ArenaPosition>("Position", {STRATA_FIELD(ArenaPosition, x), STRATA_FIELD(ArenaPosition, y)});
    simulation.reflect<ArenaVelocity>("Velocity", {STRATA_FIELD(ArenaVelocity, x), STRATA_FIELD(ArenaVelocity, y)});
    simulation.reflect<ArenaProjectile>("Projectile",
                                        {STRATA_FIELD(ArenaProjectile, owner), STRATA_FIELD(ArenaProjectile, ttl)});
}

ArenaSettings settings_from(const SceneConfig& config) {
    ArenaSettings settings;
    settings.script_seed = config.seed;
    const std::vector<double>& values = config.parameters;
    if (values.size() > 0) {
        settings.autopilot = values[0] != 0.0 ? 1U : 0U;
    }
    if (values.size() > 1) {
        settings.projectile_speed = static_cast<float>(values[1]);
    }
    return settings;
}

ArenaPosition spawn_point(const ArenaSettings& settings, std::uint32_t player) {
    const float fraction = player == 0 ? 0.2F : 0.8F;
    return ArenaPosition{settings.width * fraction, settings.height * 0.5F};
}

void create_avatars(ecs::World& world) {
    const ArenaSettings& settings = *world.resource<ArenaSettings>();
    for (std::uint32_t player = 0; player < player_count; ++player) {
        ArenaAvatar avatar;
        avatar.player = player;
        avatar.aim = player == 0 ? 0.0F : core::pi;
        const ecs::Entity entity = world.create_with(ArenaControl{}, avatar, spawn_point(settings, player), ArenaVelocity{});
        STRATA_ASSERT_MSG(entity == avatar_entity(player), "arena avatars must receive the documented entity handles");
    }
}

void clamp_axis(float& position, float& velocity, float low, float high) {
    if (position < low) {
        position = low;
        velocity = 0.0F;
    } else if (position > high) {
        position = high;
        velocity = 0.0F;
    }
}

void steer_avatar(const ArenaSettings& settings, const Command& command, ArenaAvatar& avatar, ArenaPosition& position,
                  ArenaVelocity& velocity) {
    if (avatar.stun > 0) {
        --avatar.stun;
        velocity.x *= settings.knockback_damping;
        velocity.y *= settings.knockback_damping;
    } else {
        const float scale = command.move_x != 0 && command.move_y != 0 ? diagonal_scale : 1.0F;
        velocity.x = static_cast<float>(command.move_x) * settings.avatar_speed * scale;
        velocity.y = static_cast<float>(command.move_y) * settings.avatar_speed * scale;
    }
    position.x += velocity.x * tick_seconds;
    position.y += velocity.y * tick_seconds;
    clamp_axis(position.x, velocity.x, settings.avatar_radius, settings.width - settings.avatar_radius);
    clamp_axis(position.y, velocity.y, settings.avatar_radius, settings.height - settings.avatar_radius);
    avatar.aim = static_cast<float>(command.aim) * aim_units_to_radians;
    if (avatar.cooldown > 0) {
        --avatar.cooldown;
    }
}

void add_autopilot_system(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<ArenaControl>, Read<ArenaAvatar>>, Res<ArenaSettings>>(
        simulation.world(), "autopilot", [](SystemContext& context, auto& query, auto& settings) {
            if (settings->autopilot == 0) {
                return;
            }
            const std::uint64_t seed = settings->script_seed;
            const std::uint64_t tick = context.tick();
            query.for_each_chunk(context, [seed, tick](const auto& view) {
                const auto controls = view.template write<ArenaControl>();
                const auto avatars = view.template read<ArenaAvatar>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    controls[row].bits = scripted_command(seed, avatars[row].player, tick, InputScript::varied);
                }
            });
        });
}

void add_steer_system(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Read<ArenaControl>, Write<ArenaAvatar>, Write<ArenaPosition>, Write<ArenaVelocity>>,
                                      Res<ArenaSettings>, Commands>(
        simulation.world(), "steer", [](SystemContext& context, auto& query, auto& settings_param, Commands& commands) {
            const ArenaSettings settings = *settings_param;
            query.for_each_chunk(context, [&settings, &commands](const auto& view) {
                const auto controls = view.template read<ArenaControl>();
                const auto avatars = view.template write<ArenaAvatar>();
                const auto positions = view.template write<ArenaPosition>();
                const auto velocities = view.template write<ArenaVelocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const Command command = decode_command(controls[row].bits);
                    ArenaAvatar& avatar = avatars[row];
                    steer_avatar(settings, command, avatar, positions[row], velocities[row]);
                    if (!command.fire || avatar.cooldown > 0 || avatar.stun > 0) {
                        continue;
                    }
                    const float direction_x = core::math::cos(avatar.aim);
                    const float direction_y = core::math::sin(avatar.aim);
                    const float muzzle = settings.avatar_radius + settings.projectile_radius + 1.0F;
                    const ArenaPosition origin{positions[row].x + direction_x * muzzle,
                                               positions[row].y + direction_y * muzzle};
                    const ArenaVelocity launch{direction_x * settings.projectile_speed,
                                               direction_y * settings.projectile_speed};
                    commands.at(view, row).create(origin, launch, ArenaProjectile{avatar.player, settings.projectile_ttl});
                    avatar.cooldown = settings.fire_cooldown;
                    ++avatar.shots_fired;
                }
            });
        });
}

bool outside_arena(const ArenaSettings& settings, const ArenaPosition& position) {
    return position.x < 0.0F || position.y < 0.0F || position.x > settings.width || position.y > settings.height;
}

void add_flight_system(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<ArenaPosition>, Write<ArenaProjectile>, Read<ArenaVelocity>>,
                                      Res<ArenaSettings>, Commands>(
        simulation.world(), "fly", [](SystemContext& context, auto& query, auto& settings_param, Commands& commands) {
            const ArenaSettings settings = *settings_param;
            query.for_each_chunk_parallel(context, [&settings, &commands](const auto& view) {
                const ArenaSettings local = settings;
                const auto positions = view.template write<ArenaPosition>();
                const auto projectiles = view.template write<ArenaProjectile>();
                const auto velocities = view.template read<ArenaVelocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    ArenaProjectile& projectile = projectiles[row];
                    if (projectile.ttl > 0) {
                        --projectile.ttl;
                    }
                    positions[row].x += velocities[row].x * tick_seconds;
                    positions[row].y += velocities[row].y * tick_seconds;
                    if (projectile.ttl == 0 || outside_arena(local, positions[row])) {
                        commands.at(view, row).destroy(view.entity(row));
                    }
                }
            });
        });
}

struct AvatarSpot {
    ArenaPosition position;
    bool present = false;
};

using AvatarSpots = std::array<AvatarSpot, player_count>;

ArenaVelocity knockback_away_from(const ArenaSettings& settings, const ArenaPosition& self, const AvatarSpot& other,
                                  std::uint32_t player) {
    float delta_x = other.present ? self.x - other.position.x : 0.0F;
    float delta_y = other.present ? self.y - other.position.y : 0.0F;
    const float length = core::math::sqrt(delta_x * delta_x + delta_y * delta_y);
    if (length <= 0.0F) {
        delta_x = player == 0 ? -1.0F : 1.0F;
        delta_y = 0.0F;
    } else {
        delta_x /= length;
        delta_y /= length;
    }
    return ArenaVelocity{delta_x * settings.knockback_speed, delta_y * settings.knockback_speed};
}

void add_hit_system(SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Read<ArenaPosition>, Read<ArenaProjectile>>,
                                      Query<Read<ArenaPosition>, Write<ArenaAvatar>, Write<ArenaVelocity>>,
                                      Res<ArenaSettings>, ResMut<ArenaScore>, Commands>(
        simulation.world(), "hits",
        [](SystemContext& context, auto& projectiles, auto& avatars, auto& settings_param, auto& score,
           Commands& commands) {
            const ArenaSettings settings = *settings_param;
            AvatarSpots spots{};
            avatars.for_each_chunk(context, [&spots](const auto& view) {
                const auto positions = view.template read<ArenaPosition>();
                const auto bodies = view.template write<ArenaAvatar>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    if (bodies[row].player < player_count) {
                        spots[bodies[row].player] = AvatarSpot{positions[row], true};
                    }
                }
            });
            const float reach = settings.avatar_radius + settings.projectile_radius;
            const HitTally tally = projectiles.reduce_chunks(
                context, HitTally{},
                [&spots, &commands, reach](const auto& view) {
                    const AvatarSpots local_spots = spots;
                    const float reach_squared = reach * reach;
                    const auto positions = view.template read<ArenaPosition>();
                    const auto shots = view.template read<ArenaProjectile>();
                    HitTally partial;
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (shots[row].ttl == 0) {
                            continue;
                        }
                        for (std::uint32_t victim = 0; victim < player_count; ++victim) {
                            if (victim == shots[row].owner || !local_spots[victim].present) {
                                continue;
                            }
                            const float delta_x = positions[row].x - local_spots[victim].position.x;
                            const float delta_y = positions[row].y - local_spots[victim].position.y;
                            if (delta_x * delta_x + delta_y * delta_y <= reach_squared) {
                                ++partial.taken[victim];
                                commands.at(view, row).destroy(view.entity(row));
                                break;
                            }
                        }
                    }
                    return partial;
                },
                [](HitTally left, const HitTally& right) {
                    for (std::uint32_t player = 0; player < player_count; ++player) {
                        left.taken[player] += right.taken[player];
                    }
                    return left;
                });
            for (std::uint32_t victim = 0; victim < player_count; ++victim) {
                score->hits[(victim + 1) % player_count] += tally.taken[victim];
            }
            avatars.for_each_chunk(context, [&](const auto& view) {
                const auto positions = view.template read<ArenaPosition>();
                const auto bodies = view.template write<ArenaAvatar>();
                const auto velocities = view.template write<ArenaVelocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    ArenaAvatar& avatar = bodies[row];
                    if (avatar.player >= player_count || tally.taken[avatar.player] == 0) {
                        continue;
                    }
                    avatar.hits_taken += tally.taken[avatar.player];
                    avatar.stun = settings.stun_ticks;
                    const AvatarSpot& other = spots[(avatar.player + 1) % player_count];
                    velocities[row] = knockback_away_from(settings, positions[row], other, avatar.player);
                }
            });
        });
}

template <typename Visit>
void for_each_stored_chunk(const ecs::World& world, Visit&& visit) {
    const std::size_t archetype_count = world.archetype_count();
    for (std::size_t index = 0; index < archetype_count; ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            visit(archetype, chunk);
        }
    }
}

DrawItem floor_bar(float from_x, float from_y, float unit_x, float unit_y, float length, float thickness, Color8 color) {
    return bar_item(from_x, from_y, unit_x, unit_y, length, thickness, color, DrawLayer::ground);
}

void append_floor(const ArenaSettings& settings, DrawList& out) {
    const float width = settings.width;
    const float height = settings.height;
    out.items.push_back(floor_bar(-wall_thickness, height * 0.5F, 1.0F, 0.0F, width + 2.0F * wall_thickness,
                                  height + 2.0F * wall_thickness, wall_color));
    out.items.push_back(floor_bar(0.0F, height * 0.5F, 1.0F, 0.0F, width, height, floor_color));
    out.items.push_back(floor_bar(width * 0.5F, 0.0F, 0.0F, 1.0F, height, centre_line_width, centre_line_color));
}

DrawItem owned(DrawItem item, ecs::Entity entity) {
    item.entity = entity;
    return item;
}

void append_avatar(const ArenaSettings& settings, const ArenaAvatar& avatar, const ArenaPosition& position,
                   ecs::Entity entity, DrawList& out) {
    const std::uint32_t player = std::min(avatar.player, player_count - 1);
    const float aim_x = core::math::cos(avatar.aim);
    const float aim_y = core::math::sin(avatar.aim);
    const float radius = settings.avatar_radius;
    const ShapeKind hull = player == 0 ? ShapeKind::rectangle : ShapeKind::circle;
    const bool struck = avatar.stun > 0;
    const Color8 base = struck ? struck_color : player_colors[player];
    const Color8 core_color = struck ? struck_color : palette::shade(player_colors[player]);
    DrawItem body = decoration(position.x, position.y, radius, base, hull, DrawLayer::body);
    DrawItem core_item = decoration(position.x, position.y, radius * core_fraction, core_color, hull, DrawLayer::top);
    if (player == 0) {
        body = with_heading(body, aim_x, aim_y, body_ratio);
        core_item = with_heading(core_item, aim_x, aim_y, body_ratio);
    }
    out.items.push_back(owned(body, entity));
    out.items.push_back(owned(core_item, entity));
    const float nose = player == 0 ? radius + nose_gap : radius + round_nose_gap;
    const DrawItem tip = decoration(position.x + aim_x * nose, position.y + aim_y * nose, nose_half, base,
                                    player == 0 ? ShapeKind::chevron : ShapeKind::dart, DrawLayer::top);
    out.items.push_back(owned(with_heading(tip, aim_x, aim_y, 0.8F), entity));
}

void append_projectile(const ArenaProjectile& projectile, const ArenaPosition& position, const ArenaVelocity& velocity,
                       ecs::Entity entity, DrawList& out) {
    const std::uint32_t owner = std::min(projectile.owner, player_count - 1);
    const float speed = core::math::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
    const float unit_x = speed > 0.0F ? velocity.x / speed : 1.0F;
    const float unit_y = speed > 0.0F ? velocity.y / speed : 0.0F;
    const DrawItem dart = decoration(position.x, position.y, projectile_half_length, player_colors[owner], ShapeKind::dart,
                                     DrawLayer::top);
    out.items.push_back(owned(with_heading(dart, unit_x, unit_y, projectile_width_ratio), entity));
}

}

ComponentEdit control_edit(std::uint32_t player, std::uint64_t command) noexcept {
    ComponentEdit edit;
    edit.entity = avatar_entity(player);
    edit.component = 0;
    edit.offset = static_cast<std::uint32_t>(offsetof(ArenaControl, bits));
    edit.type = ecs::FieldType::u64;
    edit.bits = command;
    return edit;
}

std::uint64_t scripted_command(std::uint64_t seed, std::uint32_t player, std::uint64_t tick,
                               InputScript script) noexcept {
    const bool steady = script == InputScript::steady;
    const std::uint64_t segment = steady ? 0 : tick / varied_segment_ticks;
    core::Pcg32 random = core::Pcg32::for_entity(core::combine64(seed, segment), script_stream + (steady ? 1U : 0U),
                                                 player);
    Command command;
    command.move_x = static_cast<std::int8_t>(random.range_i32(-1, 1));
    command.move_y = static_cast<std::int8_t>(random.range_i32(-1, 1));
    command.aim = static_cast<std::uint16_t>(random.bounded(65536U));
    command.fire = random.bounded(4) != 0;
    if (steady) {
        command.move_x = player == 0 ? std::int8_t{1} : std::int8_t{-1};
        command.fire = true;
    }
    return encode_command(command);
}

void setup_scene(SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    register_types(simulation);
    world.insert_resource(settings_from(simulation.config()));
    world.insert_resource(ArenaScore{});
    create_avatars(world);
    add_autopilot_system(simulation);
    add_steer_system(simulation);
    add_flight_system(simulation);
    add_hit_system(simulation);
}

void collect_draw_list(const SceneSimulation& simulation, DrawList& out) {
    const ecs::World& world = simulation.world();
    const ArenaSettings* settings = world.resource<ArenaSettings>();
    if (settings == nullptr) {
        return;
    }
    const std::size_t first = out.items.size();
    append_floor(*settings, out);
    if (first == 0) {
        out.static_count = out.items.size();
        out.fixed_count = out.items.size();
        out.static_revision = floor_revision;
    }
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto avatars = ecs::read_column<ArenaAvatar>(world, archetype, chunk);
        const auto positions = ecs::read_column<ArenaPosition>(world, archetype, chunk);
        if (avatars.empty() || positions.empty()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < avatars.size(); ++row) {
            append_avatar(*settings, avatars[row], positions[row], entities[row], out);
        }
    });
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto shots = ecs::read_column<ArenaProjectile>(world, archetype, chunk);
        const auto positions = ecs::read_column<ArenaPosition>(world, archetype, chunk);
        const auto velocities = ecs::read_column<ArenaVelocity>(world, archetype, chunk);
        if (shots.empty() || positions.empty() || velocities.empty()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < shots.size(); ++row) {
            append_projectile(shots[row], positions[row], velocities[row], entities[row], out);
        }
    });
}

ScoreView score(const SceneSimulation& simulation) {
    ScoreView view;
    const ecs::World& world = simulation.world();
    if (const ArenaScore* score = world.resource<ArenaScore>(); score != nullptr) {
        view.hits = score->hits;
    }
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto avatars = ecs::read_column<ArenaAvatar>(world, archetype, chunk);
        for (const ArenaAvatar& avatar : avatars) {
            if (avatar.player < player_count) {
                view.shots[avatar.player] = avatar.shots_fired;
            }
        }
        view.projectiles += static_cast<std::uint32_t>(ecs::read_column<ArenaProjectile>(world, archetype, chunk).size());
    });
    return view;
}

}
