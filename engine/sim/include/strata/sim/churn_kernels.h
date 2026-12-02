#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include "strata/sim/workload_components.h"
#include "strata/sim/workload_random.h"

namespace strata::sim::workloads::churn {

struct Settings {
    float width = 1280.0F;
    float height = 720.0F;
    std::uint32_t lifetime_min_ticks = 60;
    std::uint32_t lifetime_max_ticks = 180;
    std::uint32_t ignite_per_mille = 20;
    std::uint32_t burn_min_ticks = 20;
    std::uint32_t burn_span_ticks = 40;
    std::uint32_t mark_per_mille = 15;
    std::uint32_t unmark_per_mille = 40;
    float burn_damping = 0.97F;
    float drift_factor = 0.5F;
    std::uint32_t spawn_per_tick = 1;
};

inline constexpr std::uint32_t age_system = 0;
inline constexpr std::uint32_t ignite_system = 1;
inline constexpr std::uint32_t burn_system = 2;
inline constexpr std::uint32_t mark_system = 3;
inline constexpr std::uint32_t unmark_system = 4;
inline constexpr std::uint32_t move_system = 5;
inline constexpr std::uint32_t drift_system = 6;
inline constexpr std::uint32_t spawn_system = 7;

inline Settings make_settings(std::uint32_t entity_count) {
    Settings settings;
    const std::uint32_t mean_lifetime = (settings.lifetime_min_ticks + settings.lifetime_max_ticks) / 2;
    settings.spawn_per_tick = std::max(1U, entity_count / mean_lifetime);
    return settings;
}

struct Spawn {
    Position position;
    Velocity velocity;
    Lifetime lifetime;
    LogicalId id;
};

inline Spawn roll_spawn(core::Pcg32& random, std::uint32_t logical_id, const Settings& settings) {
    Spawn spawn;
    spawn.id.value = logical_id;
    spawn.position.x = random.next_float_range(0.0F, settings.width);
    spawn.position.y = random.next_float_range(0.0F, settings.height);
    spawn.velocity.x = random.next_float_range(-120.0F, 120.0F);
    spawn.velocity.y = random.next_float_range(-120.0F, 120.0F);
    const std::uint32_t span = settings.lifetime_max_ticks - settings.lifetime_min_ticks + 1;
    const std::uint32_t total = settings.lifetime_min_ticks + random.bounded(span);
    spawn.lifetime.total_ticks = total;
    spawn.lifetime.remaining_ticks = total;
    return spawn;
}

inline Spawn make_initial(std::uint64_t seed, std::uint32_t logical_id, const Settings& settings) {
    core::Pcg32 random = workload_stream(seed, 0, workload_setup_system, logical_id);
    Spawn spawn = roll_spawn(random, logical_id, settings);
    spawn.lifetime.remaining_ticks = 1 + random.bounded(spawn.lifetime.total_ticks);
    return spawn;
}

inline Spawn make_spawn(std::uint64_t seed, std::uint64_t tick, std::uint32_t logical_id, const Settings& settings) {
    core::Pcg32 random = workload_stream(seed, tick, spawn_system, logical_id);
    return roll_spawn(random, logical_id, settings);
}

inline bool age(Lifetime& lifetime) {
    if (lifetime.remaining_ticks > 0) {
        --lifetime.remaining_ticks;
    }
    return lifetime.remaining_ticks == 0;
}

inline std::optional<Burning> roll_ignite(std::uint64_t seed, std::uint64_t tick, const LogicalId& id,
                                          const Settings& settings) {
    core::Pcg32 random = workload_stream(seed, tick, ignite_system, id.value);
    if (random.bounded(1000) >= settings.ignite_per_mille) {
        return std::nullopt;
    }
    return Burning{settings.burn_min_ticks + random.bounded(settings.burn_span_ticks)};
}

inline bool burn(Velocity& velocity, Burning& burning, const Settings& settings) {
    velocity.x *= settings.burn_damping;
    velocity.y *= settings.burn_damping;
    if (burning.remaining_ticks > 0) {
        --burning.remaining_ticks;
    }
    return burning.remaining_ticks == 0;
}

inline bool roll_mark(std::uint64_t seed, std::uint64_t tick, const LogicalId& id, const Settings& settings) {
    core::Pcg32 random = workload_stream(seed, tick, mark_system, id.value);
    return random.bounded(1000) < settings.mark_per_mille;
}

inline bool roll_unmark(std::uint64_t seed, std::uint64_t tick, const LogicalId& id, const Settings& settings) {
    core::Pcg32 random = workload_stream(seed, tick, unmark_system, id.value);
    return random.bounded(1000) < settings.unmark_per_mille;
}

inline void move(Position& position, Velocity& velocity, const Settings& settings) {
    position.x += velocity.x * tick_seconds;
    position.y += velocity.y * tick_seconds;
    if (position.x < 0.0F || position.x > settings.width) {
        position.x = std::clamp(position.x, 0.0F, settings.width);
        velocity.x = -velocity.x;
    }
    if (position.y < 0.0F || position.y > settings.height) {
        position.y = std::clamp(position.y, 0.0F, settings.height);
        velocity.y = -velocity.y;
    }
}

inline void drift(Position& position, const Velocity& velocity, const Settings& settings) {
    const float step = tick_seconds * settings.drift_factor;
    position.x += velocity.x * step;
    position.y += velocity.y * step;
}

}
