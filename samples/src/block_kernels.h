#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include "block_components.h"
#include "strata/core/math_functions.h"
#include "strata/core/pcg32.h"
#include "strata/core/vec2.h"

namespace strata::samples::block {

inline constexpr float horde_grid_cell = 2.4F;
inline constexpr float diagonal_unit = 0.70710677F;
inline constexpr float personal_space_scale = 1.15F;
inline constexpr float separation_gain = 1.6F;
inline constexpr float deepest_push = 4.0F;
inline constexpr float yield_gain = 4.0F;
inline constexpr float held_walk = 0.5F;
inline constexpr float passing_push = 0.25F;
inline constexpr float stalled_step_fraction = 0.3F;
inline constexpr std::uint16_t deepest_mood = 60000;
inline constexpr float steering_blend = 0.3F;
inline constexpr float coincident_distance_squared = 1.0e-8F;
inline constexpr std::uint32_t neighbour_cell_cap = 12;
inline constexpr std::uint32_t sample_stride = 2654435761U;
inline constexpr float mouth_depth = 0.5F * cell_size;
inline constexpr float lane_margin = 1.0F;
inline constexpr float farthest_march = 1.0e30F;

inline constexpr std::array<core::Vec2, flow_direction_count + 1> flow_vectors = {{
    core::Vec2{0.0F, 0.0F},
    core::Vec2{0.0F, -1.0F},
    core::Vec2{1.0F, 0.0F},
    core::Vec2{0.0F, 1.0F},
    core::Vec2{-1.0F, 0.0F},
    core::Vec2{diagonal_unit, -diagonal_unit},
    core::Vec2{diagonal_unit, diagonal_unit},
    core::Vec2{-diagonal_unit, diagonal_unit},
    core::Vec2{-diagonal_unit, -diagonal_unit},
}};

template <typename Visitor>
void visit_neighbour_slots(const HordeFrame& frame, std::uint32_t item, Visitor&& visitor) {
    const sim::SpatialGrid& grid = frame.grid;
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
            const auto count = static_cast<std::uint32_t>(members.size());
            const HordeSlot* const cell_slots = frame.slots.data() + (members.data() - sorted_begin);
            if (count <= neighbour_cell_cap) {
                for (std::uint32_t member = 0; member < count; ++member) {
                    visitor(cell_slots[member], 1.0F);
                }
                continue;
            }
            const float scale = static_cast<float>(count) / static_cast<float>(neighbour_cell_cap);
            std::uint32_t member = (item * sample_stride) % count;
            for (std::uint32_t taken = 0; taken < neighbour_cell_cap; ++taken) {
                visitor(cell_slots[member], scale);
                ++member;
                if (member == count) {
                    member = 0;
                }
            }
        }
    }
}

struct CrowdPush {
    core::Vec2 push;
    float ahead = 0.0F;
    bool held_ahead = false;
};

inline CrowdPush crowd_push(const HordeFrame& frame, std::uint32_t item, core::Vec2 position, float radius,
                            core::Vec2 heading) {
    CrowdPush crowd;
    const std::uint32_t mood = frame.mood_bits[item];
    visit_neighbour_slots(frame, item, [&](const HordeSlot& other, float scale) {
        const std::uint32_t other_item = other.item();
        if (other_item == item) {
            return;
        }
        const core::Vec2 offset = position - other.position;
        const float reach = std::min((radius + other.radius) * personal_space_scale, horde_grid_cell);
        const float distance_squared = core::length_squared(offset);
        if (distance_squared >= reach * reach) {
            return;
        }
        if (distance_squared <= coincident_distance_squared) {
            crowd.push.x += item < other_item ? scale : -scale;
            return;
        }
        const bool same_way = ((mood ^ other.item_and_mood) & slot_around_bit) == 0;
        const float distance = core::math::sqrt(distance_squared);
        const float weight = std::min(reach / distance - 1.0F, deepest_push) * scale;
        const core::Vec2 away = offset * (1.0F / distance);
        crowd.push += away * (same_way ? weight : weight * passing_push);
        const float facing = -(away.x * heading.x + away.y * heading.y);
        if (facing > 0.0F && same_way) {
            crowd.ahead += weight * facing;
            crowd.held_ahead = crowd.held_ahead || (other.item_and_mood & slot_stuck_bit) != 0;
        }
    });
    return crowd;
}

struct Steering {
    core::Vec2 velocity;
    bool held = false;
};

inline float lane_fraction(std::uint32_t entity_index) noexcept {
    return static_cast<float>(((entity_index * sample_stride) >> 8U) & 0xffffU) / 65535.0F;
}

inline core::Vec2 march_target(const FieldMarch& march, core::Vec2 position, std::uint32_t entity_index) {
    const float lane = lane_fraction(entity_index);
    core::Vec2 best{march.wall_x + mouth_depth, position.y};
    float best_cost = farthest_march;
    for (std::uint32_t index = 0; index < march.count; ++index) {
        const Mouth& mouth = march.mouths[index];
        if (!mouth.open) {
            continue;
        }
        const core::Vec2 point{march.wall_x + mouth_depth, mouth.low_y + (mouth.high_y - mouth.low_y) * lane};
        const float cost = core::distance(position, point) + mouth.inner;
        if (cost < best_cost) {
            best = point;
            best_cost = cost;
        }
    }
    return best;
}

inline core::Vec2 march_heading(const FieldMarch& march, core::Vec2 position, std::uint32_t entity_index) {
    const core::Vec2 offset = march_target(march, position, entity_index) - position;
    return offset * (1.0F / core::math::sqrt(core::length_squared(offset)));
}

inline Steering steer_walker(const HordeFrame& frame, const TileTable& tiles, const WayTable& ways,
                             const FieldMarch& march, std::uint32_t item, const WalkerDefinition& definition,
                             core::Vec2 velocity) {
    const core::Vec2 position = frame.positions[item];
    const std::uint32_t column = tiles.column_of(position.x);
    const std::uint32_t row = tiles.row_of(position.y);
    const std::uint32_t road = tiles.at(column, row) & flow_direction_mask;
    const std::uint32_t way = ways.at(column, row);
    const bool goes_around = (frame.mood_bits[item] & slot_around_bit) != 0 && way != 0;
    const bool marches = !goes_around && road != 0 && march.count > 0 && position.x < march.wall_x;
    const core::Vec2 heading = marches ? march_heading(march, position, frame.entities[item].index)
                                       : flow_vectors[goes_around ? way : road];
    const CrowdPush crowd = crowd_push(frame, item, position, definition.radius, heading);
    const float walk = 1.0F - std::min(crowd.ahead * yield_gain, 1.0F);
    const core::Vec2 target =
        heading * (definition.speed * walk) + crowd.push * (definition.speed * separation_gain);
    core::Vec2 next = velocity + (target - velocity) * steering_blend;
    const float speed_squared = core::length_squared(next);
    if (speed_squared > definition.speed * definition.speed) {
        next = next * (definition.speed / core::math::sqrt(speed_squared));
    }
    return Steering{next, walk < held_walk && crowd.held_ahead};
}

constexpr std::uint32_t patience_of(std::uint32_t entity_index, std::uint32_t patience_units) noexcept {
    const std::uint32_t spread = patience_units + patience_units / 2 + 1;
    return patience_units / 4 + ((entity_index * sample_stride) >> 8U) % spread;
}

inline constexpr std::uint32_t no_cell = 0xffffffffU;
inline constexpr std::uint32_t no_item = 0xffffffffU;

struct MoveOutcome {
    core::Vec2 position;
    bool arrived = false;
    std::uint32_t pressed_cell = no_cell;
};

constexpr bool cell_can_be_attacked(std::uint8_t cell) noexcept {
    return (cell & cell_solid) == 0 && (cell & (cell_wall | cell_unit)) != 0;
}

inline MoveOutcome move_walker(const TileTable& tiles, core::Vec2 position, core::Vec2 velocity, float radius) {
    MoveOutcome outcome{position, false, no_cell};
    const bool trapped = (tiles.at_world(position.x, position.y) & cell_blocking) != 0;
    const float step_x = velocity.x * tick_seconds;
    const float step_y = velocity.y * tick_seconds;
    if (step_x != 0.0F) {
        const float probe = position.x + step_x + (step_x > 0.0F ? radius : -radius);
        const std::uint32_t column = tiles.column_of(probe);
        const std::uint32_t row = tiles.row_of(position.y);
        const std::uint8_t cell = tiles.at(column, row);
        outcome.arrived = (cell & cell_core) != 0;
        if (!outcome.arrived && (trapped || (cell & cell_blocking) == 0)) {
            outcome.position.x = position.x + step_x;
        } else if (cell_can_be_attacked(cell)) {
            outcome.pressed_cell = row * tiles.columns + column;
        }
    }
    if (step_y != 0.0F) {
        const float probe = position.y + step_y + (step_y > 0.0F ? radius : -radius);
        const std::uint32_t column = tiles.column_of(outcome.position.x);
        const std::uint32_t row = tiles.row_of(probe);
        const std::uint8_t cell = tiles.at(column, row);
        const bool reached_core = (cell & cell_core) != 0;
        outcome.arrived = outcome.arrived || reached_core;
        if (!reached_core && (trapped || (cell & cell_blocking) == 0)) {
            outcome.position.y = position.y + step_y;
        } else if (cell_can_be_attacked(cell)) {
            outcome.pressed_cell = row * tiles.columns + column;
        }
    }
    const float width = static_cast<float>(tiles.columns) * cell_size;
    const float height = static_cast<float>(tiles.rows) * cell_size;
    outcome.position.x = std::clamp(outcome.position.x, radius, width - radius);
    outcome.position.y = std::clamp(outcome.position.y, radius, height - radius);
    return outcome;
}

inline bool line_of_fire_is_clear(const TileTable& tiles, core::Vec2 from, core::Vec2 to, bool from_rooftop) noexcept {
    constexpr float never = 1.0e30F;
    const float inverse = 1.0F / cell_size;
    const float start_x = from.x * inverse;
    const float start_y = from.y * inverse;
    const float delta_x = to.x * inverse - start_x;
    const float delta_y = to.y * inverse - start_y;
    auto cell_x = static_cast<std::int32_t>(tiles.column_of(from.x));
    auto cell_y = static_cast<std::int32_t>(tiles.row_of(from.y));
    const auto last_x = static_cast<std::int32_t>(tiles.column_of(to.x));
    const auto last_y = static_cast<std::int32_t>(tiles.row_of(to.y));
    const std::int32_t step_x = last_x > cell_x ? 1 : -1;
    const std::int32_t step_y = last_y > cell_y ? 1 : -1;
    const float span_x = delta_x < 0.0F ? -delta_x : delta_x;
    const float span_y = delta_y < 0.0F ? -delta_y : delta_y;
    const float advance_x = span_x > 0.0F ? 1.0F / span_x : never;
    const float advance_y = span_y > 0.0F ? 1.0F / span_y : never;
    float reach_x = never;
    float reach_y = never;
    if (span_x > 0.0F) {
        const float edge = step_x > 0 ? static_cast<float>(cell_x + 1) - start_x : start_x - static_cast<float>(cell_x);
        reach_x = edge * advance_x;
    }
    if (span_y > 0.0F) {
        const float edge = step_y > 0 ? static_cast<float>(cell_y + 1) - start_y : start_y - static_cast<float>(cell_y);
        reach_y = edge * advance_y;
    }
    bool leaving_roof = from_rooftop;
    while (cell_x != last_x || cell_y != last_y) {
        const bool along_x = cell_y == last_y || (cell_x != last_x && reach_x < reach_y);
        if (along_x) {
            cell_x += step_x;
            reach_x += advance_x;
        } else {
            cell_y += step_y;
            reach_y += advance_y;
        }
        const std::uint8_t cell = tiles.at(static_cast<std::uint32_t>(cell_x), static_cast<std::uint32_t>(cell_y));
        if ((cell & cell_solid) != 0) {
            if (!leaving_roof) {
                return false;
            }
            continue;
        }
        leaving_roof = false;
        if ((cell & cell_wall) != 0) {
            return false;
        }
    }
    return true;
}

struct TargetChoice {
    std::uint32_t item = no_item;
    float score = 0.0F;
    std::uint32_t entity_index = 0;
};

inline TargetChoice choose_target(const HordeFrame& frame, const TileTable& tiles, const UnitDefinition& definition,
                                  core::Vec2 origin, core::Vec2 core_position, bool rooftop) {
    TargetChoice best;
    const float minimum_squared = definition.minimum_range * definition.minimum_range;
    frame.grid.visit_radius(origin, definition.range, [&](std::uint32_t item, core::Vec2 position) {
        const float distance_squared = core::length_squared(position - origin);
        if (distance_squared < minimum_squared) {
            return;
        }
        const float score =
            definition.needs_line_of_sight ? distance_squared : core::length_squared(position - core_position);
        const std::uint32_t entity_index = frame.entities[item].index;
        if (best.item != no_item &&
            (score > best.score || (!(score < best.score) && entity_index > best.entity_index))) {
            return;
        }
        if (definition.needs_line_of_sight && !line_of_fire_is_clear(tiles, origin, position, rooftop)) {
            return;
        }
        best = TargetChoice{item, score, entity_index};
    });
    return best;
}

struct CrowdBin {
    std::uint32_t count = 0;
    core::Vec2 position_sum;
    core::Vec2 velocity_sum;
};

struct CrowdAim {
    std::uint32_t walkers = 0;
    core::Vec2 point;
    core::Vec2 velocity;
};

inline CrowdAim densest_crowd(const HordeFrame& frame, const UnitDefinition& definition, core::Vec2 origin,
                              std::vector<CrowdBin>& bins) {
    const float bin_size = definition.blast_radius;
    const auto side = static_cast<std::uint32_t>(2.0F * definition.range / bin_size) + 1;
    bins.assign(static_cast<std::size_t>(side) * side, CrowdBin{});
    const core::Vec2 low{origin.x - definition.range, origin.y - definition.range};
    const float minimum_squared = definition.minimum_range * definition.minimum_range;
    frame.grid.visit_radius(origin, definition.range, [&](std::uint32_t item, core::Vec2 position) {
        if (core::length_squared(position - origin) < minimum_squared) {
            return;
        }
        const auto column = std::min(static_cast<std::uint32_t>(std::max(position.x - low.x, 0.0F) / bin_size), side - 1);
        const auto row = std::min(static_cast<std::uint32_t>(std::max(position.y - low.y, 0.0F) / bin_size), side - 1);
        CrowdBin& bin = bins[static_cast<std::size_t>(row) * side + column];
        ++bin.count;
        bin.position_sum += position;
        bin.velocity_sum += frame.velocities[item];
    });
    CrowdAim best;
    for (std::uint32_t row = 0; row < side; ++row) {
        for (std::uint32_t column = 0; column < side; ++column) {
            const CrowdBin& center = bins[static_cast<std::size_t>(row) * side + column];
            if (center.count == 0) {
                continue;
            }
            std::uint32_t around = 0;
            for (std::uint32_t near_row = row > 0 ? row - 1 : 0; near_row <= std::min(row + 1, side - 1); ++near_row) {
                for (std::uint32_t near_column = column > 0 ? column - 1 : 0;
                     near_column <= std::min(column + 1, side - 1); ++near_column) {
                    around += bins[static_cast<std::size_t>(near_row) * side + near_column].count;
                }
            }
            if (around > best.walkers) {
                const float share = 1.0F / static_cast<float>(center.count);
                best = CrowdAim{around, center.position_sum * share, center.velocity_sum * share};
            }
        }
    }
    return best;
}

inline std::uint32_t item_of_entity(const HordeFrame& frame, ecs::Entity entity) noexcept {
    if (entity.index >= frame.item_of_entity.size()) {
        return no_item;
    }
    const std::uint32_t item = frame.item_of_entity[entity.index];
    return item < frame.entities.size() && frame.entities[item] == entity ? item : no_item;
}

inline Rocket launch_rocket(core::Vec2 origin, core::Vec2 target_position, core::Vec2 target_velocity,
                            const UnitDefinition& definition, std::uint32_t kind) {
    const float flight_seconds = core::distance(origin, target_position) / definition.projectile_speed;
    const core::Vec2 aim = target_position + target_velocity * flight_seconds;
    const float ticks = core::distance(origin, aim) / (definition.projectile_speed * tick_seconds);
    const std::uint32_t fuse = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(ticks + 0.5F));
    const float per_second = 1.0F / (static_cast<float>(fuse) * tick_seconds);
    return Rocket{(aim.x - origin.x) * per_second, (aim.y - origin.y) * per_second, aim.x, aim.y, fuse, kind};
}

inline constexpr float blast_edge_fraction = 0.4F;

inline std::int32_t blast_damage(const UnitDefinition& definition, float distance) noexcept {
    const float closeness = 1.0F - std::min(distance / definition.blast_radius, 1.0F);
    const float scale = blast_edge_fraction + (1.0F - blast_edge_fraction) * closeness;
    return static_cast<std::int32_t>(static_cast<float>(definition.damage) * scale);
}

inline constexpr std::uint32_t first_wave_tick = 90;
inline constexpr std::uint32_t gate_stagger_ticks = 40;
inline constexpr std::uint32_t slowest_wave_interval = 420;
inline constexpr std::uint32_t fastest_wave_interval = 150;
inline constexpr std::uint32_t interval_shrink_divisor = 24;
inline constexpr std::uint32_t base_wave_size = 10;
inline constexpr std::uint32_t wave_growth = 5;
inline constexpr std::uint32_t held_yard_cells_per_walker = 6;
inline constexpr std::uint32_t held_breaker_percent = 10;
inline constexpr std::uint32_t sprinter_percent = 30;
inline constexpr std::uint32_t breaker_first_wave = 2;
inline constexpr std::uint32_t breaker_base_percent = 6;
inline constexpr std::uint32_t breaker_percent_cap = 20;

constexpr std::uint32_t wave_interval_at(std::uint64_t defence_tick) noexcept {
    const std::uint64_t shrink = defence_tick / interval_shrink_divisor;
    return shrink >= slowest_wave_interval - fastest_wave_interval
               ? fastest_wave_interval
               : slowest_wave_interval - static_cast<std::uint32_t>(shrink);
}

constexpr std::uint32_t wave_size_of(std::uint32_t wave) noexcept {
    return base_wave_size + wave_growth * wave;
}

constexpr std::uint32_t gate_emit_limit(std::uint32_t gate_cells) noexcept {
    return gate_cells / 2 + 1;
}

constexpr std::uint32_t held_emit_limit(std::uint32_t gate_cells) noexcept {
    return gate_cells / held_yard_cells_per_walker + 1;
}

inline std::uint8_t pick_held_kind(core::Pcg32& random) noexcept {
    const std::uint32_t roll = random.bounded(100);
    if (roll < held_breaker_percent) {
        return 2;
    }
    return roll >= 100 - sprinter_percent ? 1 : 0;
}

inline std::uint8_t pick_walker_kind(core::Pcg32& random, std::uint32_t wave) noexcept {
    const std::uint32_t roll = random.bounded(100);
    const std::uint32_t breaker_percent = std::min(breaker_base_percent + wave, breaker_percent_cap);
    if (wave >= breaker_first_wave && roll < breaker_percent) {
        return 2;
    }
    return roll >= 100 - sprinter_percent ? 1 : 0;
}

}
