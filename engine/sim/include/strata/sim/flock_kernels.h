#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "strata/core/math_functions.h"
#include "strata/core/vec2.h"
#include "strata/sim/spatial_grid.h"
#include "strata/sim/workload_components.h"
#include "strata/sim/workload_random.h"

namespace strata::sim::workloads::flock {

struct Settings {
    float width = 1000.0F;
    float height = 1000.0F;
    float radius = 20.0F;
    float separation_radius = 8.0F;
    float cohesion = 0.5F;
    float alignment = 0.1F;
    float separation = 4.0F;
    float boundary_margin = 60.0F;
    float boundary_gain = 2.0F;
    float wander = 40.0F;
    float max_speed = 60.0F;
};

inline constexpr std::uint32_t steer_system = 1;
inline constexpr float area_per_entity = 100.0F;

inline Settings make_settings(std::uint32_t entity_count) {
    Settings settings;
    const float side = core::math::sqrt(static_cast<float>(entity_count) * area_per_entity);
    settings.width = std::max(side, 200.0F);
    settings.height = settings.width;
    return settings;
}

inline Settings make_benchmark_settings(std::uint32_t entity_count) {
    Settings settings = make_settings(entity_count);
    settings.cohesion = 0.08F;
    settings.alignment = 0.02F;
    settings.separation = 20.0F;
    settings.separation_radius = 10.0F;
    settings.wander = 40.0F;
    return settings;
}

struct Spawn {
    Position position;
    Velocity velocity;
    LogicalId id;
};

inline Spawn make_boid(std::uint64_t seed, std::uint32_t logical_id, const Settings& settings) {
    core::Pcg32 random = workload_stream(seed, 0, workload_setup_system, logical_id);
    Spawn spawn;
    spawn.id.value = logical_id;
    spawn.position.x = random.next_float_range(0.0F, settings.width);
    spawn.position.y = random.next_float_range(0.0F, settings.height);
    spawn.velocity.x = random.next_float_range(-settings.max_speed, settings.max_speed) * 0.5F;
    spawn.velocity.y = random.next_float_range(-settings.max_speed, settings.max_speed) * 0.5F;
    return spawn;
}

class Snapshot {
public:
    explicit Snapshot(const Settings& settings)
        : grid_(fit_grid_config(core::Vec2{0.0F, 0.0F}, core::Vec2{settings.width, settings.height},
                                settings.radius)) {}

    void begin(std::size_t expected) {
        positions_.clear();
        velocities_.clear();
        positions_.reserve(expected);
        velocities_.reserve(expected);
    }

    void add(const Position& position, const Velocity& velocity) {
        positions_.push_back(core::Vec2{position.x, position.y});
        velocities_.push_back(core::Vec2{velocity.x, velocity.y});
    }

    void finish(std::uint32_t range_count = 1) { grid_.build(positions_, range_count); }

    void resize(std::size_t count) {
        positions_.resize(count);
        velocities_.resize(count);
    }

    void set(std::size_t item, const Position& position, const Velocity& velocity) noexcept {
        positions_[item] = core::Vec2{position.x, position.y};
        velocities_[item] = core::Vec2{velocity.x, velocity.y};
    }

    void finish_parallel(jobs::TaskContext task, jobs::JobLabel label = {}) {
        grid_.build_parallel(positions_, grid_range_count_for(positions_.size()), task, label);
    }

    std::size_t size() const noexcept { return positions_.size(); }
    core::Vec2 position(std::uint32_t item) const noexcept { return positions_[item]; }
    core::Vec2 velocity(std::uint32_t item) const noexcept { return velocities_[item]; }
    const SpatialGrid& grid() const noexcept { return grid_; }

private:
    std::vector<core::Vec2> positions_;
    std::vector<core::Vec2> velocities_;
    SpatialGrid grid_;
};

inline Velocity steer(const Snapshot& snapshot, std::uint32_t item, std::uint32_t logical_id, std::uint64_t seed,
                      std::uint64_t tick, const Settings& settings) {
    const core::Vec2 position = snapshot.position(item);
    const core::Vec2 velocity = snapshot.velocity(item);
    core::Vec2 cohesion_sum{};
    core::Vec2 alignment_sum{};
    core::Vec2 separation_sum{};
    snapshot.grid().visit_radius(position, settings.radius, [&](std::uint32_t other, core::Vec2 other_position) {
        if (other == item) {
            return;
        }
        const core::Vec2 offset = other_position - position;
        const float distance = core::math::sqrt(offset.x * offset.x + offset.y * offset.y);
        const float weight = 1.0F - distance / settings.radius;
        cohesion_sum += offset * weight;
        alignment_sum += (snapshot.velocity(other) - velocity) * weight;
        if (distance < settings.separation_radius) {
            const float closeness = 1.0F - distance / settings.separation_radius;
            separation_sum -= offset * (closeness * closeness);
        }
    });
    core::Vec2 acceleration = cohesion_sum * settings.cohesion;
    acceleration += alignment_sum * settings.alignment;
    acceleration += separation_sum * settings.separation;
    const float margin = settings.boundary_margin;
    if (position.x < margin) {
        acceleration.x += (margin - position.x) * settings.boundary_gain;
    } else if (position.x > settings.width - margin) {
        acceleration.x -= (position.x - (settings.width - margin)) * settings.boundary_gain;
    }
    if (position.y < margin) {
        acceleration.y += (margin - position.y) * settings.boundary_gain;
    } else if (position.y > settings.height - margin) {
        acceleration.y -= (position.y - (settings.height - margin)) * settings.boundary_gain;
    }
    core::Pcg32 random = workload_stream(seed, tick, steer_system, logical_id);
    const float wander_x = random.next_float() - 0.5F;
    const float wander_y = random.next_float() - 0.5F;
    acceleration.x += wander_x * settings.wander;
    acceleration.y += wander_y * settings.wander;
    core::Vec2 next = velocity + acceleration * tick_seconds;
    const float speed_squared = next.x * next.x + next.y * next.y;
    const float limit_squared = settings.max_speed * settings.max_speed;
    if (speed_squared > limit_squared) {
        next = next * (settings.max_speed / core::math::sqrt(speed_squared));
    }
    return Velocity{next.x, next.y};
}

inline void integrate(Position& position, const Velocity& velocity) {
    position.x += velocity.x * tick_seconds;
    position.y += velocity.y * tick_seconds;
}

}
