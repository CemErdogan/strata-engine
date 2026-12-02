#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "garden_components.h"
#include "strata/core/angle.h"
#include "strata/core/math_functions.h"
#include "strata/core/vec2.h"
#include "strata/samples/swarm_garden.h"
#include "strata/sim/workload_random.h"

namespace strata::samples::garden {

inline constexpr std::uint32_t steer_system_id = 0x6a7;
inline constexpr float tick_seconds = 1.0F / 60.0F;
inline constexpr float minimum_direction_distance = 1.0e-3F;
inline constexpr std::uint32_t sample_stride = 2654435761U;
inline constexpr std::uint32_t attractor_period_ticks = 720;
inline constexpr std::uint32_t repulsor_period_ticks = 540;
inline constexpr std::size_t pointer_capacity = 4;

struct PointerSource {
    core::Vec2 position;
    float direction = 1.0F;
};

struct PointerSet {
    std::array<PointerSource, pointer_capacity> items{};
    std::uint32_t count = 0;

    void add(core::Vec2 position, float direction) noexcept {
        if (count < pointer_capacity) {
            items[count] = PointerSource{position, direction};
            ++count;
        }
    }
};

inline void add_scripted_pointers(PointerSet& set, std::uint64_t tick, float width, float height) noexcept {
    const float attractor_phase =
        core::tau * static_cast<float>(tick % attractor_period_ticks) / static_cast<float>(attractor_period_ticks);
    const float repulsor_phase =
        core::tau * static_cast<float>(tick % repulsor_period_ticks) / static_cast<float>(repulsor_period_ticks);
    set.add(core::Vec2{width * (0.5F + 0.34F * core::math::cos(attractor_phase)),
                       height * (0.5F + 0.34F * core::math::sin(2.0F * attractor_phase))},
            1.0F);
    set.add(core::Vec2{width * (0.5F + 0.30F * core::math::cos(repulsor_phase + 2.1F)),
                       height * (0.5F + 0.30F * core::math::sin(repulsor_phase))},
            -1.0F);
}

inline PointerSet resolve_pointers(const GardenSettings& settings, std::uint64_t control_bits, std::uint64_t tick) {
    PointerSet set;
    const sim::WorldExtent extent{settings.width, settings.height};
    const PointerCommand manual = decode_pointer(control_bits, extent);
    if (manual.attract) {
        set.add(core::Vec2{manual.x, manual.y}, 1.0F);
    }
    if (manual.repel) {
        set.add(core::Vec2{manual.x, manual.y}, -1.0F);
    }
    if (settings.scripted_pointer != 0) {
        add_scripted_pointers(set, tick, settings.width, settings.height);
    }
    return set;
}

inline core::Vec2 pointer_acceleration(core::Vec2 position, const PointerSet& set, const GardenSettings& settings) {
    core::Vec2 total{};
    const float reach_squared = settings.pointer_reach * settings.pointer_reach;
    const float peak = settings.pointer_accel * settings.pointer_strength;
    for (std::uint32_t index = 0; index < set.count; ++index) {
        const PointerSource& source = set.items[index];
        const core::Vec2 offset = source.position - position;
        const float distance_squared = core::length_squared(offset);
        if (distance_squared >= reach_squared || distance_squared <= minimum_direction_distance) {
            continue;
        }
        const float distance = core::math::sqrt(distance_squared);
        const float falloff = 1.0F - distance / settings.pointer_reach;
        const core::Vec2 direction = offset / distance;
        if (source.direction > 0.0F) {
            const float core_scale = distance < settings.pointer_core ? distance / settings.pointer_core : 1.0F;
            const float magnitude = peak * falloff * core_scale;
            total += direction * magnitude + core::perpendicular(direction) * (magnitude * settings.pointer_swirl);
        } else {
            total -= direction * (peak * falloff);
        }
    }
    return total;
}

template <typename Visitor>
void visit_candidates(const GardenFrame& frame, std::uint32_t item, std::uint32_t cell_cap, Visitor&& visitor) {
    const sim::SpatialGrid& grid = frame.snapshot.grid();
    const sim::SpatialGridConfig& config = grid.config();
    const std::uint32_t* const sorted_begin = grid.sorted_items().data();
    const std::uint32_t cell = grid.cell_of(item);
    const std::uint32_t column = cell % config.columns;
    const std::uint32_t row = cell / config.columns;
    const std::uint32_t first_row = row > 0 ? row - 1 : 0;
    const std::uint32_t last_row = std::min(row + 1, config.rows - 1);
    const std::uint32_t first_column = column > 0 ? column - 1 : 0;
    const std::uint32_t last_column = std::min(column + 1, config.columns - 1);
    for (std::uint32_t scan_row = first_row; scan_row <= last_row; ++scan_row) {
        for (std::uint32_t scan_column = first_column; scan_column <= last_column; ++scan_column) {
            const auto members = grid.cell_items(scan_row * config.columns + scan_column);
            const std::uint32_t count = static_cast<std::uint32_t>(members.size());
            const Slot* const cell_slots = frame.slots.data() + (members.data() - sorted_begin);
            if (count <= cell_cap) {
                for (std::uint32_t member = 0; member < count; ++member) {
                    visitor(cell_slots[member], 1.0F);
                }
                continue;
            }
            const float scale = static_cast<float>(count) / static_cast<float>(cell_cap);
            std::uint32_t member = (item * sample_stride) % count;
            for (std::uint32_t taken = 0; taken < cell_cap; ++taken) {
                visitor(cell_slots[member], scale);
                ++member;
                if (member == count) {
                    member = 0;
                }
            }
        }
    }
}

struct AgentOutcome {
    core::Vec2 velocity;
    std::uint32_t vigor = 0;
    bool fed = false;
};

struct Neighbourhood {
    core::Vec2 cohesion;
    core::Vec2 alignment;
    core::Vec2 separation;
    core::Vec2 threat;
    core::Vec2 pull;
    bool contact = false;
};

inline void accumulate_prey(Neighbourhood& sums, const GardenSettings& settings, std::uint32_t species,
                            core::Vec2 offset, core::Vec2 relative_velocity, float distance, float weight,
                            float scale, std::uint32_t other_species) {
    const bool other_predator = other_species == predator_species;
    const core::Vec2 unit = distance > minimum_direction_distance ? offset / distance : core::Vec2{};
    if (other_predator) {
        sums.threat -= unit * weight;
        sums.contact = sums.contact || distance < settings.catch_radius;
        return;
    }
    if (other_species == species) {
        sums.cohesion += offset * weight;
        sums.alignment += relative_velocity * weight;
    }
    if (distance < settings.separation_radius) {
        const float closeness = 1.0F - distance / settings.separation_radius;
        sums.separation -= offset * (closeness * closeness * scale);
    }
}

inline void accumulate_predator(Neighbourhood& sums, const GardenSettings& settings, core::Vec2 offset, float distance,
                                float weight, float scale, std::uint32_t other_species) {
    if (other_species == predator_species) {
        if (distance < settings.predator_spacing) {
            const float closeness = 1.0F - distance / settings.predator_spacing;
            sums.separation -= offset * (closeness * closeness * scale);
        }
        return;
    }
    const core::Vec2 unit = distance > minimum_direction_distance ? offset / distance : core::Vec2{};
    sums.pull += unit * weight;
    sums.contact = sums.contact || distance < settings.catch_radius;
}

inline Neighbourhood gather_neighbourhood(const GardenFrame& frame, const GardenSettings& settings,
                                          std::uint32_t item, std::uint32_t species) {
    Neighbourhood sums;
    const core::Vec2 position = frame.snapshot.position(item);
    const core::Vec2 velocity = frame.snapshot.velocity(item);
    const float radius_squared = settings.radius * settings.radius;
    const bool predator = species == predator_species;
    visit_candidates(frame, item, settings.cell_cap, [&](const Slot& other, float scale) {
        if (other.item == item) {
            return;
        }
        const core::Vec2 offset = other.position - position;
        const float distance_squared = core::length_squared(offset);
        if (distance_squared > radius_squared) {
            return;
        }
        const float distance = core::math::sqrt(distance_squared);
        const float weight = (1.0F - distance / settings.radius) * scale;
        const std::uint32_t other_species = other.species;
        if (predator) {
            accumulate_predator(sums, settings, offset, distance, weight, scale, other_species);
        } else {
            accumulate_prey(sums, settings, species, offset, other.velocity - velocity, distance, weight, scale,
                            other_species);
        }
    });
    return sums;
}

inline core::Vec2 boundary_acceleration(core::Vec2 position, const GardenSettings& settings) {
    core::Vec2 acceleration{};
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
    return acceleration;
}

inline core::Vec2 pursuit_direction(core::Vec2 pull, float gain) {
    const float length = core::length(pull);
    if (length <= 0.0F) {
        return {};
    }
    return pull * (gain / std::max(length, 1.0F));
}

inline AgentOutcome steer_agent(const GardenFrame& frame, const GardenSettings& settings, const PointerSet& pointers,
                                std::uint32_t item, std::uint32_t logical_id, std::uint32_t species,
                                std::uint32_t vigor, std::uint64_t seed, std::uint64_t tick) {
    const core::Vec2 position = frame.snapshot.position(item);
    const core::Vec2 velocity = frame.snapshot.velocity(item);
    const Neighbourhood sums = gather_neighbourhood(frame, settings, item, species);
    const bool predator = species == predator_species;
    const bool charged = vigor > 0;
    AgentOutcome outcome;
    outcome.vigor = charged ? vigor - 1 : 0;
    core::Vec2 acceleration{};
    float speed_limit = settings.prey_speed;
    float wander = settings.wander;
    if (predator) {
        acceleration += sums.separation * settings.predator_separation;
        if (!charged) {
            acceleration += pursuit_direction(sums.pull, settings.pursue_gain);
            if (sums.contact) {
                outcome.vigor = settings.rest_ticks;
                outcome.fed = true;
            }
        }
        speed_limit = charged ? settings.predator_speed * 0.5F : settings.predator_speed;
        wander = settings.predator_wander;
    } else {
        acceleration += sums.cohesion * settings.prey_cohesion;
        acceleration += sums.alignment * settings.prey_alignment;
        acceleration += sums.separation * settings.prey_separation;
        acceleration += sums.threat * settings.flee_gain;
        if (!charged && sums.contact) {
            outcome.vigor = settings.startle_ticks;
        }
        speed_limit = charged ? settings.startle_speed : settings.prey_speed;
    }
    acceleration += boundary_acceleration(position, settings);
    acceleration += pointer_acceleration(position, pointers, settings);
    core::Pcg32 random = sim::workload_stream(seed, tick, steer_system_id, logical_id);
    const float wander_x = random.next_float() - 0.5F;
    const float wander_y = random.next_float() - 0.5F;
    acceleration.x += wander_x * wander;
    acceleration.y += wander_y * wander;
    core::Vec2 next = velocity + acceleration * tick_seconds;
    const float speed_squared = core::length_squared(next);
    if (speed_squared > speed_limit * speed_limit) {
        next = next * (speed_limit / core::math::sqrt(speed_squared));
    }
    outcome.velocity = next;
    return outcome;
}

}
