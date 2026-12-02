#include "block_draw.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "block_components.h"
#include "block_look.h"
#include "strata/core/math_functions.h"
#include "strata/ecs/read_view.h"
#include "strata/sim/workload_components.h"

namespace strata::samples::block {
namespace {

using sim::workloads::Position;
using sim::workloads::Velocity;

constexpr float walker_cull_margin = 4.0F;
constexpr float detail_diameter_pixels = 2.0F;
constexpr float density_bin_pixels = 3.0F;
constexpr float minimum_density_bin = 1.0F;
constexpr float packed_area_per_walker = 1.5F;
constexpr float density_floor = 0.5F;
constexpr std::uint16_t density_count_limit = 60000;
constexpr std::int64_t maximum_density_bins = 4000000;
constexpr float quarter_turn = 1.5707963F;
constexpr float full_turn = 6.2831853F;
constexpr float still_speed = 0.05F;

template <typename Visit>
void for_each_stored_chunk(const ecs::World& world, Visit&& visit) {
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            visit(archetype, chunk);
        }
    }
}

core::Vec2 unit_vector(core::Vec2 value, core::Vec2 fallback) noexcept {
    const float length = core::math::sqrt(value.x * value.x + value.y * value.y);
    return length > still_speed ? core::Vec2{value.x / length, value.y / length} : fallback;
}

sim::DrawItem box_item(float low_x, float low_y, float high_x, float high_y, sim::Color8 color,
                       sim::DrawLayer layer) noexcept {
    const float width = high_x - low_x;
    const float height = high_y - low_y;
    const float center_x = (low_x + high_x) * 0.5F;
    const float center_y = (low_y + high_y) * 0.5F;
    if (width >= height) {
        const sim::DrawItem item = sim::decoration(center_x, center_y, width * 0.5F, color, sim::ShapeKind::rectangle,
                                                   layer);
        return width == height ? item : sim::with_heading(item, 1.0F, 0.0F, height / width);
    }
    const sim::DrawItem item =
        sim::decoration(center_x, center_y, height * 0.5F, color, sim::ShapeKind::rectangle, layer);
    return sim::with_heading(item, 0.0F, 1.0F, width / height);
}

sim::DrawItem cell_box(const CellRect& rect, float inset, sim::Color8 color, sim::DrawLayer layer) noexcept {
    return box_item(static_cast<float>(rect.x) * cell_size + inset, static_cast<float>(rect.y) * cell_size + inset,
                    static_cast<float>(rect.x + rect.width) * cell_size - inset,
                    static_cast<float>(rect.y + rect.height) * cell_size - inset, color, layer);
}

core::Vec2 rect_center(const CellRect& rect) noexcept {
    return core::Vec2{(static_cast<float>(rect.x) + static_cast<float>(rect.width) * 0.5F) * cell_size,
                      (static_cast<float>(rect.y) + static_cast<float>(rect.height) * 0.5F) * cell_size};
}

std::uint32_t building_hash(const CellRect& rect) noexcept {
    std::uint32_t hash = rect.x * 73856093U ^ rect.y * 19349663U ^ rect.width * 83492791U ^ rect.height * 2654435761U;
    hash ^= hash >> 15U;
    hash *= 0x2c1b3c6dU;
    hash ^= hash >> 12U;
    hash *= 0x297a2d39U;
    hash ^= hash >> 15U;
    return hash;
}

float fraction_of(std::uint32_t hash, std::uint32_t shift) noexcept {
    return static_cast<float>((hash >> shift) & 0xffU) / 255.0F;
}

void append_rim(const CityMap& city, sim::DrawList& out) {
    const float width = city.width();
    const float height = city.height();
    constexpr sim::DrawLayer ground = sim::DrawLayer::ground;
    out.items.push_back(box_item(0.0F, 0.0F, width, cell_size, look::city_rim, ground));
    out.items.push_back(box_item(0.0F, height - cell_size, width, height, look::city_rim, ground));
    out.items.push_back(box_item(0.0F, 0.0F, cell_size, height, look::city_rim, ground));
    out.items.push_back(box_item(width - cell_size, 0.0F, width, height, look::city_rim, ground));
    const float edge = look::rim_edge_width;
    out.items.push_back(box_item(cell_size, cell_size - edge, width - cell_size, cell_size, look::rim_edge, ground));
    out.items.push_back(
        box_item(cell_size, height - cell_size, width - cell_size, height - cell_size + edge, look::rim_edge, ground));
    out.items.push_back(box_item(cell_size - edge, cell_size, cell_size, height - cell_size, look::rim_edge, ground));
    out.items.push_back(
        box_item(width - cell_size, cell_size, width - cell_size + edge, height - cell_size, look::rim_edge, ground));
}

void append_plaza(const CityMap& city, sim::DrawList& out) {
    out.items.push_back(cell_box(city.plaza, 0.0F, look::plaza_paving, sim::DrawLayer::ground));
    const core::Vec2 center = rect_center(city.core);
    const float reach = static_cast<float>(std::min(city.plaza.width, city.plaza.height)) * cell_size * 0.5F;
    out.items.push_back(sim::ring_item(center.x, center.y, reach * 0.82F, 0.5F, look::plaza_ring, sim::DrawLayer::ground));
    out.items.push_back(sim::ring_item(center.x, center.y, reach * 0.56F, 0.35F, look::plaza_ring, sim::DrawLayer::ground));
}

void append_building(const CellRect& building, sim::DrawList& out) {
    constexpr sim::DrawLayer ground = sim::DrawLayer::ground;
    const std::uint32_t hash = building_hash(building);
    const float height = fraction_of(hash, 0);
    const float low_x = static_cast<float>(building.x) * cell_size;
    const float low_y = static_cast<float>(building.y) * cell_size;
    const float high_x = static_cast<float>(building.x + building.width) * cell_size;
    const float high_y = static_cast<float>(building.y + building.height) * cell_size;
    const float shadow = look::shadow_low + (look::shadow_high - look::shadow_low) * height;
    out.items.push_back(box_item(low_x + shadow, low_y + shadow, high_x + shadow * 0.6F, high_y + shadow * 0.6F,
                                 look::building_shadow, ground));
    out.items.push_back(box_item(low_x, low_y, high_x, high_y, look::building_wall, ground));
    const sim::Color8 roof = look::mix(look::roof_low, look::roof_high, height * height);
    const float inset = look::roof_inset;
    out.items.push_back(box_item(low_x + inset, low_y + inset, high_x - inset, high_y - inset, roof, ground));
    if (std::min(building.width, building.height) < look::roof_box_min_cells) {
        return;
    }
    const float span_x = high_x - low_x - 2.0F * inset;
    const float span_y = high_y - low_y - 2.0F * inset;
    const float side = std::min(span_x, span_y) * (0.18F + 0.16F * fraction_of(hash, 8));
    const float box_x = low_x + inset + (span_x - side) * (0.2F + 0.6F * fraction_of(hash, 16));
    const float box_y = low_y + inset + (span_y - side) * (0.2F + 0.6F * fraction_of(hash, 24));
    out.items.push_back(box_item(box_x + side * 0.18F, box_y + side * 0.18F, box_x + side * 1.18F,
                                 box_y + side * 1.18F, look::building_shadow, ground));
    out.items.push_back(box_item(box_x, box_y, box_x + side, box_y + side, look::mix(roof, look::roof_box_lit, 0.3F),
                                 ground));
}

void append_gate(const CityMap& city, const GateInfo& gate, sim::DrawList& out) {
    const core::Vec2 mouth = rect_center(gate.cells);
    const core::Vec2 center{static_cast<float>(city.rampart.x) * cell_size, city.height() * 0.5F};
    const core::Vec2 inward = (center - mouth) * (1.0F / core::distance(center, mouth));
    out.items.push_back(cell_box(gate.cells, 0.0F, look::gate_mouth, sim::DrawLayer::ground));
    const float lane = static_cast<float>(avenue_width) * cell_size;
    for (std::uint32_t mark = 0; mark < 2; ++mark) {
        const float depth = cell_size * (1.6F + 1.4F * static_cast<float>(mark));
        const sim::DrawItem chevron =
            sim::decoration(mouth.x + inward.x * depth, mouth.y + inward.y * depth, lane * 0.22F,
                            look::with_alpha(look::gate_mouth, mark == 0 ? 200.0F : 120.0F), sim::ShapeKind::chevron,
                            sim::DrawLayer::ground);
        out.items.push_back(sim::with_heading(chevron, inward.x, inward.y, 1.1F));
    }
}

void append_city(const CityMap& city, sim::DrawList& out) {
    out.items.push_back(box_item(0.0F, 0.0F, city.width(), city.height(), look::asphalt, sim::DrawLayer::ground));
    for (const GateInfo& gate : city.gates) {
        for (const CellRect& run : gate.runs) {
            out.items.push_back(cell_box(run, 0.0F, look::gate_yard, sim::DrawLayer::ground));
        }
    }
    append_plaza(city, out);
    for (const CellRect& building : city.buildings) {
        append_building(building, out);
    }
    append_rim(city, out);
    for (const GateInfo& gate : city.gates) {
        append_gate(city, gate, out);
    }
}

void append_spawn_points(const ecs::World& world, sim::DrawList& out) {
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        for (const GateSite& site : ecs::read_column<GateSite>(world, archetype, chunk)) {
            if (site.side != player_gate_side) {
                continue;
            }
            const CellRect area{site.x, site.y, site.width, site.height};
            out.items.push_back(cell_box(area, 0.0F, look::spawn_floor, sim::DrawLayer::ground));
            const core::Vec2 center = cell_center(site.x + site.width / 2, site.y + site.height / 2);
            const float reach = static_cast<float>(std::min(site.width, site.height)) * cell_size * 0.5F;
            out.items.push_back(sim::ring_item(center.x, center.y, reach * 0.8F, 0.45F, look::spawn_ring,
                                               sim::DrawLayer::ground));
            out.items.push_back(sim::ring_item(center.x, center.y, reach * 0.42F, 0.6F,
                                               look::with_alpha(look::spawn_ring, 200.0F), sim::DrawLayer::ground));
            out.items.push_back(sim::decoration(center.x, center.y, 1.2F, look::spawn_ring, sim::ShapeKind::circle,
                                                sim::DrawLayer::ground));
        }
    });
}

void append_wall_seams(const CellRect& cells, std::uint32_t kind, sim::Color8 seam, sim::DrawList& out) {
    const float low_x = static_cast<float>(cells.x) * cell_size + look::wall_inset;
    const float low_y = static_cast<float>(cells.y) * cell_size + look::wall_inset;
    const float high_x = static_cast<float>(cells.x + cells.width) * cell_size - look::wall_inset;
    const float high_y = static_cast<float>(cells.y + cells.height) * cell_size - look::wall_inset;
    const float half = look::wall_seam_thickness * 0.5F;
    const bool across_x = cells.width >= cells.height;
    for (std::uint32_t line = 1; line < 3; ++line) {
        const float along = static_cast<float>(line) / 3.0F;
        if (across_x) {
            const float y = low_y + (high_y - low_y) * along;
            out.items.push_back(box_item(low_x, y - half, high_x, y + half, seam, sim::DrawLayer::body));
        } else {
            const float x = low_x + (high_x - low_x) * along;
            out.items.push_back(box_item(x - half, low_y, x + half, high_y, seam, sim::DrawLayer::body));
        }
    }
    if (kind != brick_wall_kind) {
        return;
    }
    const float span = across_x ? high_x - low_x : high_y - low_y;
    const float bricks = std::max(2.0F, static_cast<float>(std::max(cells.width, cells.height)) * 2.0F);
    for (std::uint32_t course = 0; course < 3; ++course) {
        const float offset = course % 2 == 0 ? 0.5F : 1.0F;
        for (float joint = offset; joint < bricks; joint += 1.0F) {
            const float at = span * joint / bricks;
            const float from = static_cast<float>(course) / 3.0F;
            const float to = static_cast<float>(course + 1) / 3.0F;
            if (across_x) {
                const float x = low_x + at;
                out.items.push_back(box_item(x - half, low_y + (high_y - low_y) * from, x + half,
                                             low_y + (high_y - low_y) * to, seam, sim::DrawLayer::body));
            } else {
                const float y = low_y + at;
                out.items.push_back(box_item(low_x + (high_x - low_x) * from, y - half,
                                             low_x + (high_x - low_x) * to, y + half, seam, sim::DrawLayer::body));
            }
        }
    }
}

void append_wall_cracks(const CellRect& cells, float health, sim::DrawList& out) {
    const core::Vec2 center = rect_center(cells);
    const float reach = static_cast<float>(std::max(cells.width, cells.height)) * cell_size * 0.5F;
    const float thickness = 0.42F;
    if (health < 0.67F) {
        out.items.push_back(sim::bar_item(center.x - reach * 0.62F, center.y - reach * 0.5F, 0.8F, 0.6F, reach * 1.3F,
                                          thickness, look::wall_crack, sim::DrawLayer::body));
    }
    if (health < 0.34F) {
        out.items.push_back(sim::bar_item(center.x + reach * 0.55F, center.y - reach * 0.62F, -0.55F, 0.835F,
                                          reach * 1.35F, thickness, look::wall_crack, sim::DrawLayer::body));
        out.items.push_back(sim::bar_item(center.x - reach * 0.7F, center.y + reach * 0.3F, 0.98F, -0.2F, reach * 0.8F,
                                          thickness, look::wall_crack, sim::DrawLayer::body));
    }
}

void append_walls(const ecs::World& world, sim::DrawList& out) {
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto sites = ecs::read_column<WallSite>(world, archetype, chunk);
        const auto healths = ecs::read_column<Health>(world, archetype, chunk);
        if (sites.empty() || healths.size() != sites.size()) {
            return;
        }
        for (std::size_t row = 0; row < sites.size(); ++row) {
            const WallDefinition& definition = wall_definitions[sites[row].kind];
            const CellRect cells{sites[row].x, sites[row].y, sites[row].width, sites[row].height};
            const float health = std::clamp(static_cast<float>(healths[row].points) /
                                                static_cast<float>(definition.health),
                                            0.0F, 1.0F);
            const float wear = 1.0F - health;
            const sim::Color8 fill = look::mix(definition.color, look::wall_charred, wear * 0.7F);
            out.items.push_back(cell_box(cells, 0.0F, look::wall_outline, sim::DrawLayer::body));
            out.items.push_back(cell_box(cells, look::wall_inset, fill, sim::DrawLayer::body));
            append_wall_seams(cells, sites[row].kind, look::mix(fill, look::wall_outline, 0.55F), out);
            append_wall_cracks(cells, health, out);
        }
    });
}

void append_core(const CityMap& city, const CoreState& core_state, std::uint64_t defence_ticks, sim::DrawList& out) {
    const core::Vec2 center = rect_center(city.core);
    const float health = std::clamp(static_cast<float>(core_state.health) / static_cast<float>(core_full_health),
                                    0.0F, 1.0F);
    const sim::Color8 tone = look::mix(look::core_failing, look::core_whole, health);
    float pulse = 1.0F;
    if (health > 0.0F && health < look::core_pulse_below) {
        pulse = 0.55F + 0.45F * core::math::sin(static_cast<float>(defence_ticks) * look::core_pulse_rate);
    }
    out.items.push_back(sim::decoration(center.x, center.y, look::core_pad_half, look::core_pad,
                                        sim::ShapeKind::rectangle, sim::DrawLayer::body));
    const auto lit = static_cast<std::uint32_t>(health * static_cast<float>(look::core_dial_segments) + 0.999F);
    for (std::uint32_t segment = 0; segment < look::core_dial_segments; ++segment) {
        const float angle = -quarter_turn + full_turn * (static_cast<float>(segment) + 0.5F) /
                                                static_cast<float>(look::core_dial_segments);
        const float unit_x = core::math::cos(angle);
        const float unit_y = core::math::sin(angle);
        out.items.push_back(sim::bar_item(center.x + unit_x * look::core_dial_radius,
                                          center.y + unit_y * look::core_dial_radius, unit_x, unit_y,
                                          look::core_dial_length, look::core_dial_thickness,
                                          segment < lit ? tone : look::core_dial_lost, sim::DrawLayer::body));
    }
    const float size = look::core_diamond_half * (look::core_diamond_minimum + (1.0F - look::core_diamond_minimum) * health);
    const sim::DrawItem diamond =
        sim::decoration(center.x, center.y, size, tone, sim::ShapeKind::rectangle, sim::DrawLayer::body);
    out.items.push_back(sim::with_heading(diamond, 0.70710678F, 0.70710678F, 1.0F));
    const sim::DrawItem heart = sim::decoration(center.x, center.y, size * look::core_heart_fraction,
                                                look::mix(tone, look::core_heart, 0.7F * pulse),
                                                sim::ShapeKind::rectangle, sim::DrawLayer::body);
    out.items.push_back(sim::with_heading(heart, 0.70710678F, 0.70710678F, 1.0F));
    if (core_state.arrivals_this_tick > 0) {
        out.items.push_back(
            sim::ring_item(center.x, center.y, look::core_hit_ring, 0.9F, look::unit_hurt, sim::DrawLayer::top));
    }
}

core::Vec2 unit_draw_position(const UnitSite& site, const Redeploy& redeploy) noexcept {
    const core::Vec2 destination = cell_center(site.x, site.y);
    if (redeploy.ticks == 0) {
        return destination;
    }
    const core::Vec2 origin = cell_center(redeploy.from_x, redeploy.from_y);
    const float remaining = static_cast<float>(redeploy.ticks) / static_cast<float>(redeploy_ticks);
    return destination + (origin - destination) * remaining;
}

struct UnitFrame {
    core::Vec2 center;
    core::Vec2 facing;
    const UnitDefinition* definition = nullptr;
    ecs::Entity entity;
};

void append_muzzle_streak(const UnitFrame& unit, const Target& target, std::uint32_t flash, sim::DrawList& out) {
    const float strength = static_cast<float>(flash) / static_cast<float>(flash_ticks);
    const core::Vec2 muzzle = unit.center + unit.facing * look::muzzle_reach;
    const core::Vec2 hit{target.x, target.y};
    const core::Vec2 path = hit - muzzle;
    const float length = core::math::sqrt(path.x * path.x + path.y * path.y);
    if (length < 0.5F) {
        return;
    }
    out.items.push_back(sim::bar_item(muzzle.x, muzzle.y, path.x / length, path.y / length, length,
                                      look::streak_thickness, look::with_alpha(look::muzzle_streak, 255.0F * strength),
                                      sim::DrawLayer::top));
}

void append_rocket_bloom(const UnitFrame& unit, const Target& target, std::uint32_t cooldown, sim::DrawList& out) {
    const UnitDefinition& definition = *unit.definition;
    if (cooldown == 0 || cooldown > definition.cooldown_ticks) {
        return;
    }
    const std::uint32_t elapsed = definition.cooldown_ticks - cooldown;
    const core::Vec2 path = core::Vec2{target.x, target.y} - unit.center;
    const float distance = core::math::sqrt(path.x * path.x + path.y * path.y);
    const float flight = distance / (definition.projectile_speed * tick_seconds);
    const std::uint32_t fuse = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(flight + 0.5F));
    if (elapsed < fuse || elapsed >= fuse + look::bloom_ticks) {
        return;
    }
    const float progress = static_cast<float>(elapsed - fuse) / static_cast<float>(look::bloom_ticks);
    const float fade = 1.0F - progress;
    const float blast = definition.blast_radius;
    out.items.push_back(sim::ring_item(target.x, target.y, blast * (0.3F + 0.75F * progress), 0.25F + 0.7F * fade,
                                       look::with_alpha(look::blast_ring, 240.0F * fade), sim::DrawLayer::top));
}

void append_travel(const UnitFrame& unit, const UnitSite& site, const Redeploy& redeploy, sim::DrawList& out) {
    const core::Vec2 destination = cell_center(site.x, site.y);
    const sim::Color8 color = unit.definition->color;
    out.items.push_back(sim::ring_item(destination.x, destination.y, look::unit_pad_half, look::unit_ring_band,
                                       look::with_alpha(color, 110.0F), sim::DrawLayer::body));
    const float remaining = static_cast<float>(redeploy.ticks) / static_cast<float>(redeploy_ticks);
    for (std::uint32_t dot = 1; dot <= look::travel_dots; ++dot) {
        const float along = static_cast<float>(dot) / static_cast<float>(look::travel_dots + 1);
        const core::Vec2 at = unit.center + (destination - unit.center) * along;
        out.items.push_back(sim::decoration(at.x, at.y, look::travel_dot_half,
                                            look::with_alpha(color, 90.0F + 120.0F * (1.0F - remaining)),
                                            sim::ShapeKind::circle, sim::DrawLayer::body));
    }
}

void append_units(const ecs::World& world, core::Vec2 core_position, sim::DrawList& out) {
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto sites = ecs::read_column<UnitSite>(world, archetype, chunk);
        const auto kinds = ecs::read_column<UnitKind>(world, archetype, chunk);
        const auto weapons = ecs::read_column<Weapon>(world, archetype, chunk);
        const auto targets = ecs::read_column<Target>(world, archetype, chunk);
        const auto redeploys = ecs::read_column<Redeploy>(world, archetype, chunk);
        const auto healths = ecs::read_column<Health>(world, archetype, chunk);
        if (sites.empty() || kinds.size() != sites.size() || weapons.size() != sites.size() ||
            targets.size() != sites.size() || redeploys.size() != sites.size() || healths.size() != sites.size()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < sites.size(); ++row) {
            UnitFrame unit;
            unit.definition = &unit_definitions[kinds[row].id];
            unit.center = unit_draw_position(sites[row], redeploys[row]);
            unit.entity = entities[row];
            const core::Vec2 outward = unit_vector(unit.center - core_position, core::Vec2{0.0F, -1.0F});
            const bool aimed = targets[row].x != 0.0F || targets[row].y != 0.0F;
            unit.facing = aimed ? unit_vector(core::Vec2{targets[row].x, targets[row].y} - unit.center, outward)
                                : outward;
            const bool travelling = redeploys[row].ticks > 0;
            const float health = std::clamp(static_cast<float>(healths[row].points) /
                                                static_cast<float>(unit.definition->health),
                                            0.0F, 1.0F);
            const sim::Color8 color = unit.definition->color;
            if (travelling) {
                append_travel(unit, sites[row], redeploys[row], out);
            }
            out.items.push_back(sim::DrawItem{unit.center.x, unit.center.y, look::unit_pad_half, look::unit_pad,
                                              sim::ShapeKind::circle, unit.entity});
            out.items.push_back(sim::ring_item(unit.center.x, unit.center.y, look::unit_pad_half, look::unit_ring_band,
                                               look::mix(color, look::unit_hurt, 1.0F - health), sim::DrawLayer::body));
            const bool gunner = kinds[row].id == gunner_kind;
            sim::DrawItem body{unit.center.x, unit.center.y, gunner ? look::gunner_half : look::rocketeer_half,
                               travelling ? look::mix(color, look::unit_pad, 0.45F) : color,
                               gunner ? sim::ShapeKind::chevron : sim::ShapeKind::kite, unit.entity};
            out.items.push_back(sim::with_heading(body, unit.facing.x, unit.facing.y,
                                                  gunner ? look::gunner_width : look::rocketeer_width));
            if (travelling) {
                continue;
            }
            if (gunner && weapons[row].flash > 0) {
                append_muzzle_streak(unit, targets[row], weapons[row].flash, out);
            }
            if (!gunner) {
                append_rocket_bloom(unit, targets[row], weapons[row].cooldown, out);
            }
        }
    });
}

bool view_hides(const sim::DrawView* view, float x, float y) noexcept {
    return view != nullptr && (x < view->min_x - walker_cull_margin || x > view->max_x + walker_cull_margin ||
                               y < view->min_y - walker_cull_margin || y > view->max_y + walker_cull_margin);
}

void append_rocket_trails(const ecs::World& world, const sim::DrawView* view, sim::DrawList& out) {
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto positions = ecs::read_column<Position>(world, archetype, chunk);
        const auto rockets = ecs::read_column<Rocket>(world, archetype, chunk);
        if (positions.empty() || rockets.size() != positions.size()) {
            return;
        }
        for (std::size_t row = 0; row < positions.size(); ++row) {
            const Rocket& rocket = rockets[row];
            out.items.push_back(sim::ring_item(rocket.target_x, rocket.target_y, look::reticle_radius,
                                               look::reticle_band, look::with_alpha(look::blast_ring, 110.0F),
                                               sim::DrawLayer::top));
            if (view_hides(view, positions[row].x, positions[row].y)) {
                continue;
            }
            const core::Vec2 heading = unit_vector(core::Vec2{rocket.velocity_x, rocket.velocity_y},
                                                   core::Vec2{1.0F, 0.0F});
            out.items.push_back(sim::bar_item(positions[row].x, positions[row].y, -heading.x, -heading.y,
                                              look::rocket_trail, look::rocket_trail_thickness,
                                              look::with_alpha(look::rocket_flame, 130.0F), sim::DrawLayer::body));
        }
    });
}

void append_rockets(const ecs::World& world, const sim::DrawView* view, sim::DrawList& out) {
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto positions = ecs::read_column<Position>(world, archetype, chunk);
        const auto rockets = ecs::read_column<Rocket>(world, archetype, chunk);
        if (positions.empty() || rockets.size() != positions.size()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < positions.size(); ++row) {
            if (view_hides(view, positions[row].x, positions[row].y)) {
                continue;
            }
            const core::Vec2 heading = unit_vector(core::Vec2{rockets[row].velocity_x, rockets[row].velocity_y},
                                                   core::Vec2{1.0F, 0.0F});
            const sim::DrawItem rocket{positions[row].x, positions[row].y, look::rocket_half, look::rocket_body,
                                       sim::ShapeKind::dart, entities[row]};
            out.items.push_back(sim::with_heading(rocket, heading.x, heading.y, look::rocket_width));
        }
    });
}

void append_walkers(const ecs::World& world, const sim::DrawView* view, core::Vec2 core_position,
                    sim::DrawList& out) {
    const bool culled = view != nullptr;
    const float low_x = culled ? view->min_x - walker_cull_margin : 0.0F;
    const float high_x = culled ? view->max_x + walker_cull_margin : 0.0F;
    const float low_y = culled ? view->min_y - walker_cull_margin : 0.0F;
    const float high_y = culled ? view->max_y + walker_cull_margin : 0.0F;
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto positions = ecs::read_column<Position>(world, archetype, chunk);
        const auto velocities = ecs::read_column<Velocity>(world, archetype, chunk);
        const auto kinds = ecs::read_column<WalkerKind>(world, archetype, chunk);
        const auto moods = ecs::read_column<Mood>(world, archetype, chunk);
        if (positions.empty() || kinds.size() != positions.size() || moods.size() != positions.size() ||
            velocities.size() != positions.size()) {
            return;
        }
        const auto entities = archetype.entities(chunk);
        for (std::size_t row = 0; row < positions.size(); ++row) {
            const Position position = positions[row];
            if (culled && (position.x < low_x || position.x > high_x || position.y < low_y || position.y > high_y)) {
                continue;
            }
            const WalkerDefinition& definition = walker_definitions[kinds[row].id];
            const look::WalkerLook& shape = look::walker_looks[kinds[row].id];
            const core::Vec2 here{position.x, position.y};
            const core::Vec2 heading = unit_vector(core::Vec2{velocities[row].x, velocities[row].y},
                                                   unit_vector(core_position - here, core::Vec2{1.0F, 0.0F}));
            const sim::Color8 color =
                moods[row].going_around != 0 ? look::going_around(definition.color) : definition.color;
            const sim::DrawItem body{position.x, position.y, definition.radius * shape.length_scale, color,
                                     shape.shape, entities[row]};
            out.items.push_back(sim::with_heading(body, heading.x, heading.y, shape.width_ratio));
        }
    });
}

struct DensityBin {
    std::uint16_t total = 0;
    std::array<std::uint16_t, walker_kind_count> kinds{};
};

sim::Color8 density_color(const DensityBin& bin, float saturation) noexcept {
    float red = 0.0F;
    float green = 0.0F;
    float blue = 0.0F;
    for (std::uint32_t kind = 0; kind < walker_kind_count; ++kind) {
        const float weight = static_cast<float>(bin.kinds[kind]) / static_cast<float>(bin.total);
        red += weight * static_cast<float>(walker_definitions[kind].color.r);
        green += weight * static_cast<float>(walker_definitions[kind].color.g);
        blue += weight * static_cast<float>(walker_definitions[kind].color.b);
    }
    const float fill = std::min(static_cast<float>(bin.total) / saturation, 1.0F);
    const float brightness = density_floor + (1.0F - density_floor) * fill;
    return sim::Color8{static_cast<std::uint8_t>(red * brightness), static_cast<std::uint8_t>(green * brightness),
                       static_cast<std::uint8_t>(blue * brightness), 255};
}

bool append_walker_density(const ecs::World& world, const sim::DrawView& view, sim::DrawList& out) {
    const float bin_size = std::max(density_bin_pixels / view.pixels_per_unit, minimum_density_bin);
    const float inverse = 1.0F / bin_size;
    const auto first_column = static_cast<std::int64_t>(core::math::floor(view.min_x * inverse));
    const auto first_row = static_cast<std::int64_t>(core::math::floor(view.min_y * inverse));
    const std::int64_t columns = static_cast<std::int64_t>(core::math::floor(view.max_x * inverse)) - first_column + 1;
    const std::int64_t rows = static_cast<std::int64_t>(core::math::floor(view.max_y * inverse)) - first_row + 1;
    if (columns <= 0 || rows <= 0 || columns * rows > maximum_density_bins) {
        return false;
    }
    std::vector<DensityBin> bins(static_cast<std::size_t>(columns * rows));
    for_each_stored_chunk(world, [&](const ecs::Archetype& archetype, std::uint32_t chunk) {
        const auto positions = ecs::read_column<Position>(world, archetype, chunk);
        const auto kinds = ecs::read_column<WalkerKind>(world, archetype, chunk);
        if (positions.empty() || kinds.size() != positions.size()) {
            return;
        }
        for (std::size_t row = 0; row < positions.size(); ++row) {
            const std::int64_t column = static_cast<std::int64_t>(core::math::floor(positions[row].x * inverse)) -
                                        first_column;
            const std::int64_t line = static_cast<std::int64_t>(core::math::floor(positions[row].y * inverse)) -
                                      first_row;
            if (column < 0 || line < 0 || column >= columns || line >= rows) {
                continue;
            }
            DensityBin& bin = bins[static_cast<std::size_t>(line * columns + column)];
            if (bin.total < density_count_limit) {
                ++bin.total;
                ++bin.kinds[kinds[row].id];
            }
        }
    });
    const float saturation = std::max(bin_size * bin_size / packed_area_per_walker, 1.0F);
    const float half = bin_size * 0.5F;
    for (std::int64_t line = 0; line < rows; ++line) {
        for (std::int64_t column = 0; column < columns; ++column) {
            const DensityBin& bin = bins[static_cast<std::size_t>(line * columns + column)];
            if (bin.total == 0) {
                continue;
            }
            const float x = (static_cast<float>(first_column + column) + 0.5F) * bin_size;
            const float y = (static_cast<float>(first_row + line) + 0.5F) * bin_size;
            const sim::Color8 color = density_color(bin, saturation);
            out.items.push_back(sim::decoration(x, y, half, color, sim::ShapeKind::rectangle, sim::DrawLayer::body));
        }
    }
    return true;
}

bool view_shows_single_walkers(const sim::DrawView& view) noexcept {
    return view.pixels_per_unit * 2.0F * walker_definitions[0].radius >= detail_diameter_pixels;
}

}

void draw_block_scene(const sim::SceneSimulation& simulation, const sim::DrawView* view, sim::DrawList& out) {
    const CityMap* city = city_of(simulation);
    const ecs::World& world = simulation.world();
    const CoreState* core_state = world.resource<CoreState>();
    const BlockRules* rules = world.resource<BlockRules>();
    const RunState* run = world.resource<RunState>();
    if (city == nullptr || core_state == nullptr || rules == nullptr || run == nullptr) {
        return;
    }
    const core::Vec2 core_position{rules->core_x, rules->core_y};
    append_city(*city, out);
    out.static_count = out.items.size();
    out.static_revision = rules->city_fingerprint;
    append_spawn_points(world, out);
    append_walls(world, out);
    append_core(*city, *core_state, run->defence_ticks, out);
    append_units(world, core_position, out);
    append_rocket_trails(world, view, out);
    bool detailed = view == nullptr || view_shows_single_walkers(*view);
    if (!detailed) {
        detailed = !append_walker_density(world, *view, out);
    }
    out.fixed_count = out.items.size();
    if (detailed) {
        append_walkers(world, view, core_position, out);
    }
    append_rockets(world, view, out);
}

}
