#pragma once

#include <algorithm>
#include <cstdint>

#include "strata/core/math_functions.h"
#include "strata/sim/workload_components.h"
#include "strata/sim/workload_random.h"

namespace strata::sim::workloads::particles {

struct Settings {
    float width = 1280.0F;
    float height = 720.0F;
    float gravity = 300.0F;
    float restitution = 0.6F;
    float bounce_jitter = 30.0F;
};

inline constexpr std::uint32_t accelerate_system = 0;
inline constexpr std::uint32_t integrate_system = 1;
inline constexpr std::uint32_t spin_system = 2;
inline constexpr std::uint32_t heat_system = 3;

struct Spawn {
    Position position;
    Velocity velocity;
    LogicalId id;
    Drag drag;
    Spin spin;
    Heat heat;
};

inline Spawn make_particle(std::uint64_t seed, std::uint32_t logical_id, const Settings& settings) {
    core::Pcg32 random = workload_stream(seed, 0, workload_setup_system, logical_id);
    Spawn spawn;
    spawn.id.value = logical_id;
    spawn.position.x = random.next_float_range(0.0F, settings.width);
    spawn.position.y = random.next_float_range(0.0F, settings.height);
    spawn.velocity.x = random.next_float_range(-200.0F, 200.0F);
    spawn.velocity.y = random.next_float_range(-200.0F, 200.0F);
    spawn.drag.factor = random.next_float_range(0.990F, 0.999F);
    spawn.spin.angle = random.next_float_range(0.0F, two_pi);
    spawn.spin.rate = random.next_float_range(-3.0F, 3.0F);
    return spawn;
}

inline void accelerate(Velocity& velocity, const Drag& drag, const Settings& settings) {
    velocity.y += settings.gravity * tick_seconds;
    velocity.x *= drag.factor;
    velocity.y *= drag.factor;
}

inline void integrate(Position& position, Velocity& velocity, const LogicalId& id, std::uint64_t seed,
                      std::uint64_t tick, const Settings& settings) {
    position.x += velocity.x * tick_seconds;
    position.y += velocity.y * tick_seconds;
    if (position.x < 0.0F || position.x > settings.width) {
        position.x = std::clamp(position.x, 0.0F, settings.width);
        velocity.x = -velocity.x;
    }
    if (position.y < 0.0F) {
        position.y = 0.0F;
        velocity.y = -velocity.y;
    } else if (position.y > settings.height) {
        position.y = settings.height;
        core::Pcg32 random = workload_stream(seed, tick, integrate_system, id.value);
        velocity.y = -velocity.y * settings.restitution;
        velocity.x = velocity.x * settings.restitution +
                     random.next_float_range(-settings.bounce_jitter, settings.bounce_jitter);
    }
}

inline void spin(Spin& value) {
    value.angle += value.rate * tick_seconds;
    if (value.angle > two_pi) {
        value.angle -= two_pi;
    } else if (value.angle < 0.0F) {
        value.angle += two_pi;
    }
}

inline void heat(Heat& value, const Velocity& velocity) {
    const float speed = core::math::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
    value.value = value.value * 0.97F + speed * 0.001F;
}

}
