#include "strata/samples/echo_arena.h"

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
#include "echo_look.h"

namespace strata::samples::echo {
namespace {

struct EchoControl {
    std::uint64_t bits = 0;
};

struct EchoAvatar {
    std::uint32_t player = 0;
    std::uint32_t health = starting_health;
    std::uint32_t cooldown = 0;
    std::uint32_t stun = 0;
    std::uint32_t dash_ticks = 0;
    std::uint32_t dash_cooldown = 0;
    std::uint32_t hits_taken = 0;
    std::uint32_t shots_fired = 0;
    std::uint32_t hurt = 0;
    float aim_x = 1.0F;
    float aim_y = 0.0F;
    float dash_x = 0.0F;
    float dash_y = 0.0F;
};

struct EchoPosition {
    float x = 0.0F;
    float y = 0.0F;
};

struct EchoVelocity {
    float x = 0.0F;
    float y = 0.0F;
};

struct EchoShot {
    std::uint32_t owner = 0;
    std::uint32_t ttl = 0;
};

struct EchoSettings {
    std::uint64_t script_seed = 0;
    float avatar_speed = 100.0F;
    float acceleration = 1400.0F;
    float avatar_half = 9.0F;
    float shot_speed = 220.0F;
    float shot_radius = 3.0F;
    float dash_speed = 260.0F;
    float knockback_speed = 150.0F;
    float knockback_damping = 0.85F;
    float muzzle_gap = 1.0F;
    std::uint32_t shot_ttl = 80;
    std::uint32_t fire_cooldown = 24;
    std::uint32_t stun_ticks = 10;
    std::uint32_t hurt_ticks = hurt_flash_ticks;
    std::uint32_t dash_length = 8;
    std::uint32_t dash_recharge = 90;
    std::uint32_t autopilot = 1;
};

struct EchoMatch {
    std::array<std::uint32_t, player_count> score{};
    std::uint32_t round = 1;
    std::uint32_t round_timer = 0;
    std::uint32_t last_winner = 0;
    std::uint32_t clear_shots = 0;
    std::uint32_t round_age = 0;
};

struct HitTally {
    std::array<std::uint32_t, player_count> taken{};
};

constexpr float tick_seconds = 1.0F / static_cast<float>(sim::ticks_per_second);
constexpr float diagonal_scale = 0.70710678F;
constexpr float aim_units_to_radians = core::tau / 65536.0F;
constexpr std::uint32_t script_stream = 0xe3c1U;
constexpr std::uint32_t pattern_count = 6;
constexpr std::uint32_t lock_chance = 5;
constexpr std::uint32_t fire_chance = 3;
constexpr std::uint32_t dash_chance = 5;
constexpr std::uint64_t dash_press_ticks = 3;
constexpr float spawn_fraction_left = 0.14F;
constexpr float spawn_fraction_right = 0.86F;
constexpr float turn_cos = 0.95533649F;
constexpr float turn_sin = 0.29552021F;
constexpr std::uint32_t round_age_limit = 1U << 20U;
constexpr std::uint64_t arena_static_revision = 0xec40a7e3ULL;

using ecs::Commands;
using ecs::Query;
using ecs::Read;
using ecs::Res;
using ecs::ResMut;
using ecs::SystemContext;
using ecs::Write;

void register_types(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    const ecs::ComponentId control_id = world.register_component<EchoControl>();
    STRATA_ASSERT_MSG(control_id == 0, "the echo arena control component must be the first registered component");
    world.register_component<EchoAvatar>();
    world.register_component<EchoPosition>();
    world.register_component<EchoVelocity>();
    world.register_component<EchoShot>();
    simulation.reflect<EchoControl>("Control", {STRATA_FIELD(EchoControl, bits)});
    simulation.reflect<EchoAvatar>(
        "Avatar", {STRATA_FIELD(EchoAvatar, player), STRATA_FIELD(EchoAvatar, health), STRATA_FIELD(EchoAvatar, cooldown),
                   STRATA_FIELD(EchoAvatar, stun), STRATA_FIELD(EchoAvatar, dash_ticks),
                   STRATA_FIELD(EchoAvatar, dash_cooldown), STRATA_FIELD(EchoAvatar, hits_taken),
                   STRATA_FIELD(EchoAvatar, shots_fired), STRATA_FIELD(EchoAvatar, aim_x),
                   STRATA_FIELD(EchoAvatar, aim_y)});
    simulation.reflect<EchoPosition>("Position", {STRATA_FIELD(EchoPosition, x), STRATA_FIELD(EchoPosition, y)});
    simulation.reflect<EchoVelocity>("Velocity", {STRATA_FIELD(EchoVelocity, x), STRATA_FIELD(EchoVelocity, y)});
    simulation.reflect<EchoShot>("Shot", {STRATA_FIELD(EchoShot, owner), STRATA_FIELD(EchoShot, ttl)});
}

EchoSettings settings_from(const sim::SceneConfig& config) {
    EchoSettings settings;
    settings.script_seed = config.seed;
    const std::vector<double>& values = config.parameters;
    if (values.size() > 0) {
        settings.autopilot = values[0] != 0.0 ? 1U : 0U;
    }
    if (values.size() > 1) {
        settings.shot_speed = static_cast<float>(values[1]);
    }
    return settings;
}

EchoPosition spawn_point(std::uint32_t player) {
    const float fraction = player == 0 ? spawn_fraction_left : spawn_fraction_right;
    return EchoPosition{arena_width * fraction, arena_height * 0.5F};
}

EchoAvatar fresh_avatar(std::uint32_t player) {
    EchoAvatar avatar;
    avatar.player = player;
    avatar.aim_x = player == 0 ? 1.0F : -1.0F;
    return avatar;
}

void create_avatars(ecs::World& world) {
    for (std::uint32_t player = 0; player < player_count; ++player) {
        const ecs::Entity entity =
            world.create_with(EchoControl{}, fresh_avatar(player), spawn_point(player), EchoVelocity{});
        STRATA_ASSERT_MSG(entity == avatar_entity(player), "echo arena avatars must receive the documented handles");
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

void push_out_of_pillar(const Pillar& pillar, float half, EchoPosition& position, EchoVelocity& velocity) {
    const float delta_x = position.x - pillar.x;
    const float delta_y = position.y - pillar.y;
    const float reach = pillar.half + half;
    const float overlap_x = reach - (delta_x < 0.0F ? -delta_x : delta_x);
    const float overlap_y = reach - (delta_y < 0.0F ? -delta_y : delta_y);
    if (overlap_x <= 0.0F || overlap_y <= 0.0F) {
        return;
    }
    if (overlap_x < overlap_y) {
        position.x += delta_x < 0.0F ? -overlap_x : overlap_x;
        velocity.x = 0.0F;
    } else {
        position.y += delta_y < 0.0F ? -overlap_y : overlap_y;
        velocity.y = 0.0F;
    }
}

bool inside_pillar(const EchoPosition& position, float margin) {
    for (const Pillar& pillar : pillars) {
        const float delta_x = position.x - pillar.x;
        const float delta_y = position.y - pillar.y;
        const float reach = pillar.half + margin;
        if (delta_x >= -reach && delta_x <= reach && delta_y >= -reach && delta_y <= reach) {
            return true;
        }
    }
    return false;
}

bool outside_arena(const EchoPosition& position) {
    return position.x < 0.0F || position.y < 0.0F || position.x > arena_width || position.y > arena_height;
}

bool shot_is_spent(const EchoSettings& settings, const EchoPosition& position, const EchoShot& shot) {
    return shot.ttl == 0 || outside_arena(position) || inside_pillar(position, settings.shot_radius);
}

struct Spot {
    EchoPosition position;
    bool present = false;
    bool vulnerable = false;
};

using Spots = std::array<Spot, player_count>;

void turn_towards(float wanted_x, float wanted_y, EchoAvatar& avatar) {
    const float dot = avatar.aim_x * wanted_x + avatar.aim_y * wanted_y;
    if (dot >= turn_cos) {
        avatar.aim_x = wanted_x;
        avatar.aim_y = wanted_y;
        return;
    }
    const float cross = avatar.aim_x * wanted_y - avatar.aim_y * wanted_x;
    const float sine = cross < 0.0F ? -turn_sin : turn_sin;
    const float turned_x = avatar.aim_x * turn_cos - avatar.aim_y * sine;
    const float turned_y = avatar.aim_x * sine + avatar.aim_y * turn_cos;
    const float length = core::math::sqrt(turned_x * turned_x + turned_y * turned_y);
    avatar.aim_x = turned_x / length;
    avatar.aim_y = turned_y / length;
}

void face_towards(const Spot& other, const EchoPosition& self, EchoAvatar& avatar) {
    if (!other.present) {
        return;
    }
    const float delta_x = other.position.x - self.x;
    const float delta_y = other.position.y - self.y;
    const float length = core::math::sqrt(delta_x * delta_x + delta_y * delta_y);
    if (length > 0.0F) {
        turn_towards(delta_x / length, delta_y / length, avatar);
    }
}

void accelerate_towards(float target_x, float target_y, float step, EchoVelocity& velocity) {
    const float delta_x = target_x - velocity.x;
    const float delta_y = target_y - velocity.y;
    const float distance = core::math::sqrt(delta_x * delta_x + delta_y * delta_y);
    if (distance <= step) {
        velocity.x = target_x;
        velocity.y = target_y;
        return;
    }
    velocity.x += delta_x * (step / distance);
    velocity.y += delta_y * (step / distance);
}

void begin_dash(const Command& command, EchoAvatar& avatar, const EchoSettings& settings) {
    float direction_x = static_cast<float>(command.move_x);
    float direction_y = static_cast<float>(command.move_y);
    const float length = core::math::sqrt(direction_x * direction_x + direction_y * direction_y);
    if (length > 0.0F) {
        direction_x /= length;
        direction_y /= length;
    } else {
        direction_x = avatar.aim_x;
        direction_y = avatar.aim_y;
    }
    avatar.dash_x = direction_x;
    avatar.dash_y = direction_y;
    avatar.dash_ticks = settings.dash_length;
    avatar.dash_cooldown = settings.dash_recharge;
}

void drive_avatar(const EchoSettings& settings, const Command& command, const Spot& other, EchoAvatar& avatar,
                  EchoPosition& position, EchoVelocity& velocity) {
    if (avatar.cooldown > 0) {
        --avatar.cooldown;
    }
    if (avatar.dash_cooldown > 0) {
        --avatar.dash_cooldown;
    }
    if (command.lock_on && other.present) {
        face_towards(other, position, avatar);
    } else {
        const float angle = static_cast<float>(command.aim) * aim_units_to_radians;
        turn_towards(core::math::cos(angle), core::math::sin(angle), avatar);
    }
    if (avatar.stun > 0) {
        --avatar.stun;
        velocity.x *= settings.knockback_damping;
        velocity.y *= settings.knockback_damping;
    } else if (avatar.dash_ticks > 0) {
        --avatar.dash_ticks;
        velocity.x = avatar.dash_x * settings.dash_speed;
        velocity.y = avatar.dash_y * settings.dash_speed;
        if (avatar.dash_ticks == 0) {
            velocity.x = avatar.dash_x * settings.avatar_speed;
            velocity.y = avatar.dash_y * settings.avatar_speed;
        }
    } else {
        if (command.dash && avatar.dash_cooldown == 0) {
            begin_dash(command, avatar, settings);
        }
        if (avatar.dash_ticks > 0) {
            velocity.x = avatar.dash_x * settings.dash_speed;
            velocity.y = avatar.dash_y * settings.dash_speed;
        } else {
            const float scale = command.move_x != 0 && command.move_y != 0 ? diagonal_scale : 1.0F;
            const float target_x = static_cast<float>(command.move_x) * settings.avatar_speed * scale;
            const float target_y = static_cast<float>(command.move_y) * settings.avatar_speed * scale;
            accelerate_towards(target_x, target_y, settings.acceleration * tick_seconds, velocity);
        }
    }
    position.x += velocity.x * tick_seconds;
    position.y += velocity.y * tick_seconds;
    clamp_axis(position.x, velocity.x, settings.avatar_half, arena_width - settings.avatar_half);
    clamp_axis(position.y, velocity.y, settings.avatar_half, arena_height - settings.avatar_half);
    for (const Pillar& pillar : pillars) {
        push_out_of_pillar(pillar, settings.avatar_half, position, velocity);
    }
}

void add_autopilot_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<EchoControl>, Read<EchoAvatar>>, Res<EchoSettings>>(
        simulation.world(), "autopilot", [](SystemContext& context, auto& query, auto& settings) {
            if (settings->autopilot == 0) {
                return;
            }
            const std::uint64_t seed = settings->script_seed;
            const std::uint64_t tick = context.tick();
            query.for_each_chunk(context, [seed, tick](const auto& view) {
                const auto controls = view.template write<EchoControl>();
                const auto avatars = view.template read<EchoAvatar>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    controls[row].bits = scripted_command(seed, avatars[row].player, tick, sim::InputScript::varied);
                }
            });
        });
}

void add_steer_system(sim::SceneSimulation& simulation) {
    simulation.scheduler()
        .add_system<Query<Read<EchoControl>, Write<EchoAvatar>, Write<EchoPosition>, Write<EchoVelocity>>,
                    Res<EchoSettings>, Res<EchoMatch>, Commands>(
            simulation.world(), "steer",
            [](SystemContext& context, auto& query, auto& settings_param, auto& match, Commands& commands) {
                const EchoSettings settings = *settings_param;
                const bool frozen = match->round_timer > 0;
                Spots spots{};
                query.for_each_chunk(context, [&spots](const auto& view) {
                    const auto positions = view.template write<EchoPosition>();
                    const auto avatars = view.template write<EchoAvatar>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (avatars[row].player < player_count) {
                            spots[avatars[row].player].position = positions[row];
                            spots[avatars[row].player].present = true;
                        }
                    }
                });
                query.for_each_chunk(context, [&settings, &commands, &spots, frozen](const auto& view) {
                    const auto controls = view.template read<EchoControl>();
                    const auto avatars = view.template write<EchoAvatar>();
                    const auto positions = view.template write<EchoPosition>();
                    const auto velocities = view.template write<EchoVelocity>();
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        EchoAvatar& avatar = avatars[row];
                        if (avatar.player >= player_count) {
                            continue;
                        }
                        if (avatar.hurt > 0) {
                            --avatar.hurt;
                        }
                        if (frozen) {
                            velocities[row] = EchoVelocity{};
                            continue;
                        }
                        const Command command = decode_command(controls[row].bits);
                        drive_avatar(settings, command, spots[(avatar.player + 1) % player_count], avatars[row],
                                     positions[row], velocities[row]);
                        if (!command.fire || avatar.cooldown > 0 || avatar.stun > 0 || avatar.dash_ticks > 0) {
                            continue;
                        }
                        const float muzzle = settings.avatar_half + settings.shot_radius + settings.muzzle_gap;
                        const EchoPosition origin{positions[row].x + avatar.aim_x * muzzle,
                                                  positions[row].y + avatar.aim_y * muzzle};
                        const EchoVelocity launch{avatar.aim_x * settings.shot_speed,
                                                  avatar.aim_y * settings.shot_speed};
                        commands.at(view, row).create(origin, launch, EchoShot{avatar.player, settings.shot_ttl});
                        avatar.cooldown = settings.fire_cooldown;
                        ++avatar.shots_fired;
                    }
                });
            });
}

void add_flight_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<EchoPosition>, Write<EchoShot>, Read<EchoVelocity>>,
                                      Res<EchoSettings>, Res<EchoMatch>, Commands>(
        simulation.world(), "fly",
        [](SystemContext& context, auto& query, auto& settings_param, auto& match, Commands& commands) {
            const EchoSettings settings = *settings_param;
            const bool clear = match->clear_shots != 0;
            query.for_each_chunk_parallel(context, [&settings, &commands, clear](const auto& view) {
                const EchoSettings local = settings;
                const auto positions = view.template write<EchoPosition>();
                const auto shots = view.template write<EchoShot>();
                const auto velocities = view.template read<EchoVelocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    EchoShot& shot = shots[row];
                    if (shot.ttl > 0) {
                        --shot.ttl;
                    }
                    positions[row].x += velocities[row].x * tick_seconds;
                    positions[row].y += velocities[row].y * tick_seconds;
                    if (clear || shot_is_spent(local, positions[row], shot)) {
                        commands.at(view, row).destroy(view.entity(row));
                    }
                }
            });
        });
}

EchoVelocity knockback_away_from(const EchoSettings& settings, const EchoPosition& self, const Spot& other,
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
    return EchoVelocity{delta_x * settings.knockback_speed, delta_y * settings.knockback_speed};
}

bool is_vulnerable(const EchoAvatar& avatar, bool frozen) {
    return !frozen && avatar.health > 0 && avatar.stun == 0 && avatar.dash_ticks == 0;
}

void settle_round(EchoMatch& match, const std::array<std::uint32_t, player_count>& health) {
    if (match.round_timer > 0) {
        return;
    }
    const bool first_down = health[0] == 0;
    const bool second_down = health[1] == 0;
    if (!first_down && !second_down) {
        return;
    }
    match.round_timer = round_pause_ticks;
    if (first_down && second_down) {
        match.last_winner = 3;
    } else if (first_down) {
        match.last_winner = 2;
        ++match.score[1];
    } else {
        match.last_winner = 1;
        ++match.score[0];
    }
}

void add_hit_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Read<EchoPosition>, Read<EchoShot>>,
                                      Query<Read<EchoPosition>, Write<EchoAvatar>, Write<EchoVelocity>>,
                                      Res<EchoSettings>, ResMut<EchoMatch>, Commands>(
        simulation.world(), "hits",
        [](SystemContext& context, auto& shots_query, auto& avatars, auto& settings_param, auto& match,
           Commands& commands) {
            const EchoSettings settings = *settings_param;
            const bool frozen = match->round_timer > 0;
            const bool clearing = match->clear_shots != 0;
            Spots spots{};
            avatars.for_each_chunk(context, [&spots, frozen](const auto& view) {
                const auto positions = view.template read<EchoPosition>();
                const auto bodies = view.template write<EchoAvatar>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    if (bodies[row].player < player_count) {
                        spots[bodies[row].player] =
                            Spot{positions[row], true, is_vulnerable(bodies[row], frozen)};
                    }
                }
            });
            const float reach = settings.avatar_half + settings.shot_radius;
            const HitTally tally = shots_query.reduce_chunks(
                context, HitTally{},
                [&spots, &commands, &settings, reach, clearing](const auto& view) {
                    const Spots local_spots = spots;
                    const float reach_squared = reach * reach;
                    const auto positions = view.template read<EchoPosition>();
                    const auto shots = view.template read<EchoShot>();
                    HitTally partial;
                    for (std::uint32_t row = 0; row < view.size(); ++row) {
                        if (clearing || shot_is_spent(settings, positions[row], shots[row])) {
                            continue;
                        }
                        for (std::uint32_t victim = 0; victim < player_count; ++victim) {
                            if (victim == shots[row].owner || !local_spots[victim].present ||
                                !local_spots[victim].vulnerable) {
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
            std::array<std::uint32_t, player_count> health_after{};
            avatars.for_each_chunk(context, [&](const auto& view) {
                const auto positions = view.template read<EchoPosition>();
                const auto bodies = view.template write<EchoAvatar>();
                const auto velocities = view.template write<EchoVelocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    EchoAvatar& avatar = bodies[row];
                    if (avatar.player >= player_count) {
                        continue;
                    }
                    const std::uint32_t taken = tally.taken[avatar.player];
                    if (taken > 0) {
                        avatar.health -= std::min(avatar.health, taken);
                        avatar.hits_taken += taken;
                        avatar.stun = settings.stun_ticks;
                        avatar.hurt = settings.hurt_ticks;
                        avatar.dash_ticks = 0;
                        const Spot& other = spots[(avatar.player + 1) % player_count];
                        velocities[row] = knockback_away_from(settings, positions[row], other, avatar.player);
                    }
                    health_after[avatar.player] = avatar.health;
                }
            });
            settle_round(*match, health_after);
        });
}

void add_referee_system(sim::SceneSimulation& simulation) {
    simulation.scheduler().add_system<Query<Write<EchoAvatar>, Write<EchoPosition>, Write<EchoVelocity>>,
                                      ResMut<EchoMatch>>(
        simulation.world(), "referee", [](SystemContext& context, auto& avatars, auto& match) {
            match->clear_shots = 0;
            if (match->round_age < round_age_limit) {
                ++match->round_age;
            }
            if (match->round_timer == 0) {
                return;
            }
            --match->round_timer;
            if (match->round_timer > 0) {
                return;
            }
            ++match->round;
            match->round_age = 0;
            match->clear_shots = 1;
            avatars.for_each_chunk(context, [](const auto& view) {
                const auto bodies = view.template write<EchoAvatar>();
                const auto positions = view.template write<EchoPosition>();
                const auto velocities = view.template write<EchoVelocity>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    const std::uint32_t player = std::min(bodies[row].player, player_count - 1);
                    const std::uint32_t hits_taken = bodies[row].hits_taken;
                    const std::uint32_t shots_fired = bodies[row].shots_fired;
                    bodies[row] = fresh_avatar(player);
                    bodies[row].hits_taken = hits_taken;
                    bodies[row].shots_fired = shots_fired;
                    positions[row] = spawn_point(player);
                    velocities[row] = EchoVelocity{};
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

sim::DrawItem ground_bar(float from_x, float from_y, float unit_x, float unit_y, float length, float thickness,
                         sim::Color8 color) {
    return sim::bar_item(from_x, from_y, unit_x, unit_y, length, thickness, color, sim::DrawLayer::ground);
}

void append_floor(sim::DrawList& out) {
    const float wall = wall_thickness;
    out.items.push_back(ground_bar(-wall, arena_height * 0.5F, 1.0F, 0.0F, arena_width + 2.0F * wall,
                                   arena_height + 2.0F * wall, look::wall));
    out.items.push_back(ground_bar(0.0F, arena_height * 0.5F, 1.0F, 0.0F, arena_width, arena_height, look::floor_plate));
    out.items.push_back(ground_bar(arena_width * 0.5F, 0.0F, 0.0F, 1.0F, arena_height, look::court_line_width,
                                   look::court_line));
}

void append_pillars(sim::DrawList& out) {
    for (const Pillar& pillar : pillars) {
        out.items.push_back(sim::decoration(pillar.x, pillar.y, pillar.half, look::pillar_body, sim::ShapeKind::rectangle));
        out.items.push_back(sim::decoration(pillar.x - look::pillar_cap_shift, pillar.y - look::pillar_cap_shift,
                                            pillar.half - look::pillar_cap_inset, look::pillar_cap,
                                            sim::ShapeKind::rectangle));
    }
}

sim::DrawItem owned(sim::DrawItem item, ecs::Entity entity) {
    item.entity = entity;
    return item;
}

sim::DrawItem hull_item(std::uint32_t player, float x, float y, float half, sim::Color8 color, float aim_x, float aim_y,
                        sim::DrawLayer layer) {
    sim::DrawItem item = sim::decoration(x, y, half, color, player == 0 ? sim::ShapeKind::rectangle : sim::ShapeKind::circle,
                                         layer);
    if (player == 0) {
        item = sim::with_heading(item, aim_x, aim_y, look::body_ratio);
    }
    return item;
}

struct BodyPaint {
    sim::Color8 hull;
    sim::Color8 core;
    sim::Color8 nose;
};

BodyPaint body_paint(const EchoAvatar& avatar, std::uint32_t player) {
    if (avatar.health == 0) {
        return BodyPaint{look::with_alpha(look::struck, 0), look::with_alpha(look::struck, 0),
                         look::with_alpha(look::struck, 0)};
    }
    if (avatar.hurt > 0) {
        return BodyPaint{look::struck, look::struck, look::struck};
    }
    const sim::Color8 base = player_colors[player];
    return BodyPaint{base, look::shaded(base), base};
}

void append_square_outline(float x, float y, float half, float aim_x, float aim_y, sim::Color8 color,
                           ecs::Entity entity, sim::DrawList& out) {
    const float across = half * look::body_ratio;
    const float side_x = -aim_y;
    const float side_y = aim_x;
    const float band = look::outline_band;
    for (const float sign : {1.0F, -1.0F}) {
        const float front_x = x + aim_x * half * sign;
        const float front_y = y + aim_y * half * sign;
        out.items.push_back(owned(sim::bar_item(front_x - side_x * across, front_y - side_y * across, side_x, side_y,
                                                2.0F * across, band, color),
                                  entity));
        const float flank_x = x + side_x * across * sign;
        const float flank_y = y + side_y * across * sign;
        out.items.push_back(owned(sim::bar_item(flank_x - aim_x * half, flank_y - aim_y * half, aim_x, aim_y, 2.0F * half,
                                                band, color),
                                  entity));
    }
}

void append_round_outline(float x, float y, float half, sim::Color8 color, ecs::Entity entity, sim::DrawList& out) {
    out.items.push_back(owned(sim::ring_item(x, y, half, look::outline_band, color), entity));
    for (std::uint32_t filler = 0; filler < 3; ++filler) {
        out.items.push_back(owned(sim::decoration(x, y, half, look::with_alpha(color, 0), sim::ShapeKind::circle,
                                                  sim::DrawLayer::top),
                                  entity));
    }
}

void append_avatar(const EchoSettings& settings, const EchoAvatar& avatar, const EchoPosition& position,
                   ecs::Entity entity, sim::DrawList& out) {
    const std::uint32_t player = std::min(avatar.player, player_count - 1);
    const sim::Color8 base = player_colors[player];
    const float half = player == 0 ? settings.avatar_half : settings.avatar_half + 0.5F;
    const float aim_x = avatar.aim_x;
    const float aim_y = avatar.aim_y;
    const BodyPaint paint = body_paint(avatar, player);
    out.items.push_back(owned(hull_item(player, position.x, position.y, half, paint.hull, aim_x, aim_y,
                                        sim::DrawLayer::body),
                              entity));
    out.items.push_back(owned(hull_item(player, position.x, position.y, settings.avatar_half * look::core_fraction,
                                        paint.core, aim_x, aim_y, sim::DrawLayer::top),
                              entity));
    const float nose_distance = player == 0 ? look::nose_distance : look::round_nose_distance;
    sim::DrawItem nose = sim::decoration(position.x + aim_x * nose_distance, position.y + aim_y * nose_distance,
                                         look::nose_half, paint.nose,
                                         player == 0 ? sim::ShapeKind::chevron : sim::ShapeKind::dart, sim::DrawLayer::top);
    out.items.push_back(owned(sim::with_heading(nose, aim_x, aim_y, look::nose_ratio), entity));
    const sim::Color8 outline = look::with_alpha(base, avatar.health == 0 ? 255 : 0);
    if (player == 0) {
        append_square_outline(position.x, position.y, half, aim_x, aim_y, outline, entity, out);
    } else {
        append_round_outline(position.x, position.y, half, outline, entity, out);
    }
    const float health_width = static_cast<float>(starting_health) * look::health_segment +
                               static_cast<float>(starting_health - 1) * look::health_gap;
    const float health_left = position.x - health_width * 0.5F;
    for (std::uint32_t segment = 0; segment < starting_health; ++segment) {
        const float from = health_left + static_cast<float>(segment) * (look::health_segment + look::health_gap);
        const sim::Color8 color = segment < avatar.health ? base : look::health_lost;
        out.items.push_back(owned(sim::bar_item(from, position.y + look::health_rise, 1.0F, 0.0F, look::health_segment,
                                                look::health_thickness, color),
                                  entity));
    }
}

void append_shot(const EchoShot& shot, const EchoPosition& position, const EchoVelocity& velocity, ecs::Entity entity,
                 sim::DrawList& out) {
    const std::uint32_t owner = std::min(shot.owner, player_count - 1);
    const float speed = core::math::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
    const float unit_x = speed > 0.0F ? velocity.x / speed : 1.0F;
    const float unit_y = speed > 0.0F ? velocity.y / speed : 0.0F;
    sim::DrawItem dart = sim::decoration(position.x, position.y, look::shot_half_length, player_colors[owner],
                                         sim::ShapeKind::dart, sim::DrawLayer::top);
    out.items.push_back(owned(sim::with_heading(dart, unit_x, unit_y, look::shot_width_ratio), entity));
}

}

sim::ComponentEdit control_edit(std::uint32_t player, std::uint64_t command) noexcept {
    sim::ComponentEdit edit;
    edit.entity = avatar_entity(player);
    edit.component = 0;
    edit.offset = static_cast<std::uint32_t>(offsetof(EchoControl, bits));
    edit.type = ecs::FieldType::u64;
    edit.bits = command;
    return edit;
}

std::uint64_t scripted_command(std::uint64_t seed, std::uint32_t player, std::uint64_t tick,
                               sim::InputScript script) noexcept {
    const bool steady = script == sim::InputScript::steady;
    const std::uint64_t segment = steady ? 0 : tick / script_segment_ticks;
    const std::uint64_t phase = steady ? 0 : tick % script_segment_ticks;
    core::Pcg32 random = core::Pcg32::for_entity(core::combine64(seed, segment), script_stream + (steady ? 1U : 0U),
                                                 player);
    const std::int8_t toward = player == 0 ? std::int8_t{1} : std::int8_t{-1};
    const std::int8_t vertical = random.bounded(2) == 0 ? std::int8_t{-1} : std::int8_t{1};
    Command command;
    switch (random.bounded(pattern_count)) {
    case 0:
    case 1:
        command.move_y = vertical;
        break;
    case 2:
        command.move_x = toward;
        command.move_y = vertical;
        break;
    case 3:
        command.move_x = static_cast<std::int8_t>(-toward);
        command.move_y = vertical;
        break;
    case 4:
        command.move_x = toward;
        break;
    default:
        break;
    }
    command.aim = static_cast<std::uint16_t>(random.bounded(65536U));
    command.lock_on = random.bounded(lock_chance) != 0;
    command.fire = random.bounded(fire_chance) != 0;
    command.dash = random.bounded(dash_chance) == 0 && phase < dash_press_ticks;
    if (steady) {
        command.move_x = toward;
        command.move_y = 0;
        command.fire = true;
        command.lock_on = true;
        command.dash = false;
    }
    return encode_command(command);
}

void setup_scene(sim::SceneSimulation& simulation) {
    ecs::World& world = simulation.world();
    register_types(simulation);
    world.insert_resource(settings_from(simulation.config()));
    world.insert_resource(EchoMatch{});
    create_avatars(world);
    add_autopilot_system(simulation);
    add_steer_system(simulation);
    add_flight_system(simulation);
    add_hit_system(simulation);
    add_referee_system(simulation);
}

sim::WorldExtent extent_of(const sim::SceneSimulation&) {
    return sim::WorldExtent{arena_width, arena_height};
}

void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out) {
    const ecs::World& world = simulation.world();
    const EchoSettings* settings = world.resource<EchoSettings>();
    const EchoMatch* match = world.resource<EchoMatch>();
    if (settings == nullptr || match == nullptr) {
        return;
    }
    const std::size_t first = out.items.size();
    append_floor(out);
    append_pillars(out);
    if (first == 0) {
        out.static_count = out.items.size();
        out.fixed_count = out.items.size();
        out.static_revision = arena_static_revision;
    }
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto avatars = ecs::read_column<EchoAvatar>(world, archetype, chunk);
        const auto positions = ecs::read_column<EchoPosition>(world, archetype, chunk);
        if (avatars.empty() || positions.empty()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < avatars.size(); ++row) {
            append_avatar(*settings, avatars[row], positions[row], entities[row], out);
        }
    });
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto shots = ecs::read_column<EchoShot>(world, archetype, chunk);
        const auto positions = ecs::read_column<EchoPosition>(world, archetype, chunk);
        const auto velocities = ecs::read_column<EchoVelocity>(world, archetype, chunk);
        if (shots.empty() || positions.empty() || velocities.empty()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < shots.size(); ++row) {
            append_shot(shots[row], positions[row], velocities[row], entities[row], out);
        }
    });
}

Summary summarize(const sim::SceneSimulation& simulation) {
    Summary summary;
    const ecs::World& world = simulation.world();
    if (const EchoMatch* match = world.resource<EchoMatch>(); match != nullptr) {
        summary.score = match->score;
        summary.round = match->round;
        summary.round_timer = match->round_timer;
        summary.round_age = match->round_age;
        summary.last_winner = match->last_winner;
    }
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto avatars = ecs::read_column<EchoAvatar>(world, archetype, chunk);
        const auto positions = ecs::read_column<EchoPosition>(world, archetype, chunk);
        for (std::size_t row = 0; row < avatars.size() && row < positions.size(); ++row) {
            const EchoAvatar& avatar = avatars[row];
            if (avatar.player >= player_count) {
                continue;
            }
            summary.health[avatar.player] = avatar.health;
            summary.hits_taken[avatar.player] = avatar.hits_taken;
            summary.shots_fired[avatar.player] = avatar.shots_fired;
            summary.dash_ready[avatar.player] = avatar.dash_cooldown == 0 && avatar.health > 0;
            summary.dashing[avatar.player] = avatar.dash_ticks > 0;
            summary.hurt[avatar.player] = avatar.hurt;
            summary.x[avatar.player] = positions[row].x;
            summary.y[avatar.player] = positions[row].y;
            summary.aim_x[avatar.player] = avatar.aim_x;
            summary.aim_y[avatar.player] = avatar.aim_y;
        }
        summary.projectiles += static_cast<std::uint32_t>(ecs::read_column<EchoShot>(world, archetype, chunk).size());
    });
    return summary;
}

}
