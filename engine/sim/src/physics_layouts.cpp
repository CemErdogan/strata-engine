#include "strata/sim/physics_layouts.h"

#include <algorithm>

#include "strata/core/math_functions.h"
#include "strata/core/pcg32.h"
#include "strata/sim/physics_kernels.h"
#include "strata/sim/workload_random.h"

namespace strata::sim::physics {
namespace {

using workloads::LogicalId;
using workloads::Position;
using workloads::Velocity;

constexpr float wall_half_thickness = 1.0F;
constexpr float ground_half_thickness = 1.0F;
constexpr float pile_spacing = 2.0F;
constexpr float pile_min_half = 0.5F;
constexpr float pile_jitter = 0.1F;
constexpr float pile_headroom = 4.0F;
constexpr float pile_side_margin = 1.0F;
constexpr float rubble_brick_half = 0.5F;
constexpr float rubble_projectile_radius = 0.9F;
constexpr float rubble_column_gap = 0.02F;
constexpr float rubble_layer_gap = 0.01F;
constexpr float rubble_tower_gap = 4.0F;
constexpr float rubble_left_margin = 14.0F;
constexpr float rubble_right_margin = 10.0F;
constexpr float rubble_headroom = 10.0F;
constexpr std::uint32_t rubble_bodies_per_tower = 150;
constexpr std::uint32_t rubble_bodies_per_projectile = 100;
constexpr std::uint32_t rubble_circle_course_period = 4;
constexpr std::uint32_t rubble_projectile_columns = 4;

void add_container(PhysicsLayout& layout, std::uint32_t first_static_id) {
    const float width = layout.settings.world_width;
    const float height = layout.settings.world_height;
    const Body ground = make_static_box(width * 0.5F, ground_half_thickness, 0.0F, 0.6F);
    const Body wall = make_static_box(wall_half_thickness, height * 0.5F, 0.0F, 0.2F);
    layout.bodies.push_back(BodySpec{LogicalId{first_static_id}, Position{width * 0.5F, height - ground_half_thickness},
                                     Velocity{}, ground, true});
    layout.bodies.push_back(
        BodySpec{LogicalId{first_static_id + 1}, Position{wall_half_thickness, height * 0.5F}, Velocity{}, wall, true});
    layout.bodies.push_back(BodySpec{LogicalId{first_static_id + 2},
                                     Position{width - wall_half_thickness, height * 0.5F}, Velocity{}, wall, true});
}

Settings make_settings(float max_half_extent, float width, float height, float gravity) {
    Settings settings;
    settings.gravity_y = gravity;
    settings.world_width = width;
    settings.world_height = height;
    settings.max_grid_half_extent = max_half_extent;
    return settings;
}

float ground_top(const Settings& settings) noexcept {
    return settings.world_height - 2.0F * ground_half_thickness;
}

BodySpec make_pile_body(std::uint64_t seed, std::uint32_t id, std::uint32_t columns, float first_x, float top,
                        std::uint32_t changed_chunk_percent) {
    core::Pcg32 random = workload_stream(seed, 0, pile_setup_system, id);
    const bool circle = random.bounded(2) == 0;
    const float half_x = random.next_float_range(pile_min_half, pile_max_half_extent);
    const float half_y = circle ? half_x : random.next_float_range(pile_min_half, pile_max_half_extent);
    const float jitter = random.next_float_range(-pile_jitter, pile_jitter);
    const float drift = random.next_float_range(-0.5F, 0.5F);
    const std::uint32_t column = id % columns;
    const std::uint32_t row = id / columns;
    BodySpec spec;
    spec.id = LogicalId{id};
    spec.position.x = first_x + (static_cast<float>(column) + 0.5F) * pile_spacing + jitter;
    spec.position.y = top - (static_cast<float>(row) + 0.5F) * pile_spacing;
    spec.is_static = workloads::starts_dormant(id, changed_chunk_percent);
    const ShapeKind shape = circle ? ShapeKind::circle : ShapeKind::box;
    if (spec.is_static) {
        spec.body = make_static_box(half_x, half_y, 0.1F, 0.5F);
        spec.body.shape = shape;
    } else {
        spec.body = make_dynamic_body(shape, half_x, half_y, 1.0F, 0.1F, 0.5F);
        spec.velocity = Velocity{drift, 0.0F};
    }
    return spec;
}

struct TowerPlan {
    std::uint32_t bodies = 0;
    std::uint32_t width = 0;
    bool circle_column = false;
};

std::vector<TowerPlan> plan_towers(std::uint64_t seed, std::uint32_t tower_bodies) {
    const std::uint32_t tower_count = std::max(2U, (tower_bodies + rubble_bodies_per_tower / 2) / rubble_bodies_per_tower);
    std::vector<TowerPlan> towers(tower_count);
    for (std::uint32_t index = 0; index < tower_count; ++index) {
        core::Pcg32 random = workload_stream(seed, 1, rubble_setup_system, index);
        towers[index].bodies = tower_bodies / tower_count + (index < tower_bodies % tower_count ? 1U : 0U);
        towers[index].width = 4 + random.bounded(4);
        towers[index].circle_column = index % 3 == 2;
    }
    return towers;
}

std::uint32_t tower_layers(const TowerPlan& tower) noexcept {
    return (tower.bodies + tower.width - 1) / tower.width;
}

float tower_width(const TowerPlan& tower) noexcept {
    return static_cast<float>(tower.width) * (2.0F * rubble_brick_half + rubble_column_gap);
}

void add_tower(PhysicsLayout& layout, std::uint64_t seed, const TowerPlan& tower, float first_x,
               std::uint32_t& next_id) {
    const float top = ground_top(layout.settings);
    const float step_x = 2.0F * rubble_brick_half + rubble_column_gap;
    const float step_y = 2.0F * rubble_brick_half + rubble_layer_gap;
    for (std::uint32_t index = 0; index < tower.bodies; ++index) {
        const std::uint32_t column = index % tower.width;
        const std::uint32_t layer = index / tower.width;
        const std::uint32_t id = next_id++;
        core::Pcg32 random = workload_stream(seed, 0, rubble_setup_system, id);
        const bool circle = tower.circle_column || layer % rubble_circle_course_period == rubble_circle_course_period - 1;
        const float jitter = circle ? random.next_float_range(-0.03F, 0.03F) : 0.0F;
        BodySpec spec;
        spec.id = LogicalId{id};
        spec.position.x = first_x + (static_cast<float>(column) + 0.5F) * step_x + jitter;
        spec.position.y = top - rubble_brick_half - rubble_layer_gap - static_cast<float>(layer) * step_y;
        spec.body = circle ? make_dynamic_body(ShapeKind::circle, rubble_brick_half, rubble_brick_half, 1.0F, 0.2F, 0.4F)
                           : make_dynamic_body(ShapeKind::box, rubble_brick_half, rubble_brick_half, 1.0F, 0.05F, 0.6F);
        layout.bodies.push_back(spec);
    }
}

void add_projectiles(PhysicsLayout& layout, std::uint64_t seed, std::uint32_t count, float speed,
                     std::uint32_t& next_id) {
    const float top = ground_top(layout.settings);
    const float spacing = 2.0F * rubble_projectile_radius + 0.4F;
    for (std::uint32_t index = 0; index < count; ++index) {
        const std::uint32_t id = next_id++;
        core::Pcg32 random = workload_stream(seed, 0, rubble_setup_system, id);
        const std::uint32_t column = index % rubble_projectile_columns;
        const std::uint32_t row = index / rubble_projectile_columns;
        BodySpec spec;
        spec.id = LogicalId{id};
        spec.position.x = 2.0F * wall_half_thickness + 1.5F + static_cast<float>(column) * spacing;
        spec.position.y = top - rubble_projectile_radius - 1.0F - static_cast<float>(row) * spacing;
        spec.velocity.x = speed * random.next_float_range(0.8F, 1.2F);
        spec.velocity.y = -speed * random.next_float_range(0.1F, 0.4F);
        spec.body = make_dynamic_body(ShapeKind::circle, rubble_projectile_radius, rubble_projectile_radius, 4.0F, 0.3F,
                                      0.3F);
        layout.bodies.push_back(spec);
    }
}

}

Body make_dynamic_body(ShapeKind shape, float half_x, float half_y, float density, float restitution, float friction) {
    Body body;
    body.shape = shape;
    body.half_x = half_x;
    body.half_y = shape == ShapeKind::circle ? half_x : half_y;
    body.inverse_mass = 1.0F / (density * area_of(shape, body.half_x, body.half_y));
    body.restitution = restitution;
    body.friction = friction;
    return body;
}

Body make_static_box(float half_x, float half_y, float restitution, float friction) {
    Body body;
    body.shape = ShapeKind::box;
    body.half_x = half_x;
    body.half_y = half_y;
    body.inverse_mass = 0.0F;
    body.restitution = restitution;
    body.friction = friction;
    return body;
}

PhysicsLayout make_pile_layout(std::uint64_t seed, std::uint32_t dynamic_count, std::uint32_t changed_chunk_percent) {
    const std::uint32_t columns =
        std::max(4U, static_cast<std::uint32_t>(core::math::sqrt(2.0F * static_cast<float>(dynamic_count))) + 1U);
    const std::uint32_t rows = (dynamic_count + columns - 1) / columns;
    const float first_x = 2.0F * wall_half_thickness + pile_side_margin;
    const float width = 2.0F * first_x + static_cast<float>(columns) * pile_spacing;
    const float height = 2.0F * ground_half_thickness + static_cast<float>(rows) * pile_spacing + pile_headroom;
    PhysicsLayout layout;
    layout.settings = make_settings(pile_max_half_extent, width, height, 20.0F);
    layout.bodies.reserve(static_cast<std::size_t>(dynamic_count) + 3);
    const float top = ground_top(layout.settings);
    for (std::uint32_t id = 0; id < dynamic_count; ++id) {
        layout.bodies.push_back(make_pile_body(seed, id, columns, first_x, top, changed_chunk_percent));
    }
    add_container(layout, dynamic_count);
    return layout;
}

PhysicsLayout make_rubble_layout(std::uint64_t seed, std::uint32_t dynamic_count, const RubbleParameters& parameters) {
    const std::uint32_t projectiles = std::max(1U, dynamic_count / rubble_bodies_per_projectile);
    const std::uint32_t tower_bodies = dynamic_count > projectiles ? dynamic_count - projectiles : 0U;
    const std::vector<TowerPlan> towers = plan_towers(seed, tower_bodies);
    float width = rubble_left_margin + rubble_right_margin;
    std::uint32_t tallest = 0;
    for (const TowerPlan& tower : towers) {
        width += tower_width(tower) + rubble_tower_gap;
        tallest = std::max(tallest, tower_layers(tower));
    }
    const float height = 2.0F * ground_half_thickness +
                         static_cast<float>(tallest) * (2.0F * rubble_brick_half + rubble_layer_gap) + rubble_headroom;
    PhysicsLayout layout;
    layout.settings = make_settings(rubble_max_half_extent, width, height, parameters.gravity);
    layout.bodies.reserve(static_cast<std::size_t>(dynamic_count) + 3);
    std::uint32_t next_id = 0;
    add_projectiles(layout, seed, projectiles, parameters.projectile_speed, next_id);
    float first_x = rubble_left_margin;
    for (const TowerPlan& tower : towers) {
        add_tower(layout, seed, tower, first_x, next_id);
        first_x += tower_width(tower) + rubble_tower_gap;
    }
    add_container(layout, next_id);
    return layout;
}

std::uint32_t dynamic_body_count(const PhysicsLayout& layout) noexcept {
    std::uint32_t count = 0;
    for (const BodySpec& spec : layout.bodies) {
        count += spec.is_static ? 0U : 1U;
    }
    return count;
}

}
