#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

#include "strata/core/math_functions.h"
#include "strata/core/vec2.h"
#include "strata/sim/physics_components.h"
#include "strata/sim/workload_components.h"

namespace strata::sim::physics {

struct SolverBody {
    core::Vec2 position;
    core::Vec2 velocity;
    core::Vec2 half;
    float inverse_mass = 0.0F;
    float restitution = 0.0F;
    float friction = 0.0F;
    ShapeKind shape = ShapeKind::box;
    std::uint32_t logical_id = 0;
};

struct Contact {
    std::uint32_t body_a = 0;
    std::uint32_t body_b = 0;
    std::uint32_t logical_a = 0;
    std::uint32_t logical_b = 0;
    core::Vec2 normal;
    core::Vec2 point;
    float penetration = 0.0F;
    float mass = 0.0F;
    float bias = 0.0F;
    float friction = 0.0F;
    float restitution = 0.0F;
    float approach_speed = 0.0F;
    float normal_impulse = 0.0F;
    float tangent_impulse = 0.0F;
};

constexpr std::uint64_t contact_key(const Contact& contact) noexcept {
    return (static_cast<std::uint64_t>(contact.logical_a) << 32U) | contact.logical_b;
}

struct LogicalPairOrder {
    constexpr bool operator()(const Contact& left, const Contact& right) const noexcept {
        return contact_key(left) < contact_key(right);
    }
};

constexpr bool is_dynamic(const SolverBody& body) noexcept {
    return body.inverse_mass > 0.0F;
}

constexpr bool fits_grid(const SolverBody& body, const Settings& settings) noexcept {
    return body.half.x <= settings.max_grid_half_extent && body.half.y <= settings.max_grid_half_extent;
}

constexpr bool owns_pair(const SolverBody& first, const SolverBody& second) noexcept {
    const bool first_dynamic = is_dynamic(first);
    const bool second_dynamic = is_dynamic(second);
    if (first_dynamic != second_dynamic) {
        return first_dynamic;
    }
    return first.logical_id < second.logical_id;
}

constexpr float magnitude(float value) noexcept {
    return value < 0.0F ? -value : value;
}

constexpr float sign_or_positive(float value) noexcept {
    return value < 0.0F ? -1.0F : 1.0F;
}

using core::dot;
using core::perpendicular;

inline float body_mass(const Body& body) noexcept {
    return body.inverse_mass > 0.0F ? 1.0F / body.inverse_mass : 0.0F;
}

inline float area_of(ShapeKind shape, float half_x, float half_y) noexcept {
    if (shape == ShapeKind::circle) {
        return 3.1415927F * half_x * half_x;
    }
    return 4.0F * half_x * half_y;
}

inline SolverBody make_solver_body(const workloads::Position& position, const workloads::Velocity& velocity,
                                   const Body& body, workloads::LogicalId id, const Settings& settings) noexcept {
    SolverBody result;
    result.position = core::Vec2{position.x, position.y};
    result.half = core::Vec2{body.half_x, body.half_y};
    result.inverse_mass = body.inverse_mass;
    result.restitution = body.restitution;
    result.friction = body.friction;
    result.shape = body.shape;
    result.logical_id = id.value;
    if (body.inverse_mass > 0.0F) {
        result.velocity.x = velocity.x + settings.gravity_x * workloads::tick_seconds;
        result.velocity.y = velocity.y + settings.gravity_y * workloads::tick_seconds;
    }
    return result;
}

inline SolverBody make_static_solver_body(const workloads::Position& position, const Body& body,
                                          workloads::LogicalId id) noexcept {
    SolverBody result;
    result.position = core::Vec2{position.x, position.y};
    result.half = core::Vec2{body.half_x, body.half_y};
    result.inverse_mass = 0.0F;
    result.restitution = body.restitution;
    result.friction = body.friction;
    result.shape = body.shape;
    result.logical_id = id.value;
    return result;
}

struct Manifold {
    core::Vec2 normal;
    core::Vec2 point;
    float penetration = 0.0F;
};

inline std::optional<Manifold> collide_circles(const SolverBody& a, const SolverBody& b, float margin) noexcept {
    const core::Vec2 offset = b.position - a.position;
    const float reach = a.half.x + b.half.x;
    const float distance_squared = dot(offset, offset);
    const float limit = reach + margin;
    if (distance_squared >= limit * limit) {
        return std::nullopt;
    }
    const float distance = core::math::sqrt(distance_squared);
    Manifold manifold;
    manifold.normal = distance > 0.0F ? offset / distance : core::Vec2{0.0F, 1.0F};
    manifold.penetration = reach - distance;
    manifold.point = a.position + manifold.normal * (a.half.x - manifold.penetration * 0.5F);
    return manifold;
}

inline std::optional<Manifold> collide_boxes(const SolverBody& a, const SolverBody& b, float margin) noexcept {
    const core::Vec2 offset = b.position - a.position;
    const float overlap_x = a.half.x + b.half.x - magnitude(offset.x);
    const float overlap_y = a.half.y + b.half.y - magnitude(offset.y);
    if (overlap_x <= -margin || overlap_y <= -margin) {
        return std::nullopt;
    }
    Manifold manifold;
    if (overlap_x < overlap_y) {
        manifold.normal = core::Vec2{sign_or_positive(offset.x), 0.0F};
        manifold.penetration = overlap_x;
    } else {
        manifold.normal = core::Vec2{0.0F, sign_or_positive(offset.y)};
        manifold.penetration = overlap_y;
    }
    const float left = std::max(a.position.x - a.half.x, b.position.x - b.half.x);
    const float right = std::min(a.position.x + a.half.x, b.position.x + b.half.x);
    const float top = std::max(a.position.y - a.half.y, b.position.y - b.half.y);
    const float bottom = std::min(a.position.y + a.half.y, b.position.y + b.half.y);
    manifold.point = core::Vec2{(left + right) * 0.5F, (top + bottom) * 0.5F};
    return manifold;
}

inline std::optional<Manifold> collide_box_circle(const SolverBody& box, const SolverBody& circle, float margin) noexcept {
    const core::Vec2 local = circle.position - box.position;
    const core::Vec2 clamped{std::clamp(local.x, -box.half.x, box.half.x), std::clamp(local.y, -box.half.y, box.half.y)};
    const float radius = circle.half.x;
    const core::Vec2 outside = local - clamped;
    const float distance_squared = dot(outside, outside);
    Manifold manifold;
    if (distance_squared > 0.0F) {
        const float limit = radius + margin;
        if (distance_squared >= limit * limit) {
            return std::nullopt;
        }
        const float distance = core::math::sqrt(distance_squared);
        manifold.normal = outside / distance;
        manifold.penetration = radius - distance;
        manifold.point = box.position + clamped;
        return manifold;
    }
    const float depth_x = box.half.x - magnitude(local.x);
    const float depth_y = box.half.y - magnitude(local.y);
    if (depth_x < depth_y) {
        manifold.normal = core::Vec2{sign_or_positive(local.x), 0.0F};
        manifold.penetration = depth_x + radius;
    } else {
        manifold.normal = core::Vec2{0.0F, sign_or_positive(local.y)};
        manifold.penetration = depth_y + radius;
    }
    manifold.point = circle.position;
    return manifold;
}

inline std::optional<Manifold> collide_ordered(const SolverBody& a, const SolverBody& b, float margin) noexcept {
    if (a.shape == ShapeKind::circle && b.shape == ShapeKind::circle) {
        return collide_circles(a, b, margin);
    }
    if (a.shape == ShapeKind::box && b.shape == ShapeKind::box) {
        return collide_boxes(a, b, margin);
    }
    if (a.shape == ShapeKind::box) {
        return collide_box_circle(a, b, margin);
    }
    std::optional<Manifold> flipped = collide_box_circle(b, a, margin);
    if (flipped) {
        flipped->normal = -flipped->normal;
    }
    return flipped;
}

constexpr bool bounds_overlap(const SolverBody& a, const SolverBody& b, float margin) noexcept {
    return magnitude(b.position.x - a.position.x) < a.half.x + b.half.x + margin &&
           magnitude(b.position.y - a.position.y) < a.half.y + b.half.y + margin;
}

inline std::optional<Contact> collide(std::span<const SolverBody> bodies, std::uint32_t first, std::uint32_t second,
                                      float margin) noexcept {
    const SolverBody& first_body = bodies[first];
    const SolverBody& second_body = bodies[second];
    if (!is_dynamic(first_body) && !is_dynamic(second_body)) {
        return std::nullopt;
    }
    if (!bounds_overlap(first_body, second_body, margin)) {
        return std::nullopt;
    }
    const bool first_owns = owns_pair(first_body, second_body);
    const std::uint32_t slot_a = first_owns ? first : second;
    const std::uint32_t slot_b = first_owns ? second : first;
    const SolverBody& a = bodies[slot_a];
    const SolverBody& b = bodies[slot_b];
    const std::optional<Manifold> manifold = collide_ordered(a, b, margin);
    if (!manifold) {
        return std::nullopt;
    }
    Contact contact;
    contact.body_a = slot_a;
    contact.body_b = slot_b;
    contact.logical_a = a.logical_id;
    contact.logical_b = b.logical_id;
    contact.normal = manifold->normal;
    contact.point = manifold->point;
    contact.penetration = manifold->penetration;
    return contact;
}

inline std::uint32_t cached_slot_count(const ContactCache& cache) noexcept {
    return std::min(cache.count, warm_start_slots);
}

inline const WarmStart* find_warm_start(const ContactCache& cache, std::uint32_t partner) noexcept {
    const std::uint32_t count = cached_slot_count(cache);
    for (std::uint32_t index = 0; index < count; ++index) {
        if (cache.slots[index].partner == partner) {
            return &cache.slots[index];
        }
    }
    return nullptr;
}

inline void apply_impulse(SolverBody& a, SolverBody& b, core::Vec2 impulse) noexcept {
    a.velocity -= impulse * a.inverse_mass;
    b.velocity += impulse * b.inverse_mass;
}

inline void prepare_contact(Contact& contact, std::span<const SolverBody> bodies, const ContactCache& owner_cache,
                            const Settings& settings) noexcept {
    const SolverBody& a = bodies[contact.body_a];
    const SolverBody& b = bodies[contact.body_b];
    contact.mass = 1.0F / (a.inverse_mass + b.inverse_mass);
    contact.friction = core::math::sqrt(a.friction * b.friction);
    contact.restitution = std::max(a.restitution, b.restitution);
    contact.approach_speed = dot(b.velocity - a.velocity, contact.normal);
    if (contact.restitution > 0.0F && contact.approach_speed < -settings.restitution_threshold) {
        contact.bias = -contact.restitution * contact.approach_speed;
    } else {
        contact.bias = contact.penetration < 0.0F ? contact.penetration / workloads::tick_seconds : 0.0F;
    }
    contact.normal_impulse = 0.0F;
    contact.tangent_impulse = 0.0F;
    if (const WarmStart* warm = find_warm_start(owner_cache, contact.logical_b)) {
        contact.normal_impulse = warm->normal_impulse;
        contact.tangent_impulse = warm->tangent_impulse;
    }
}

inline void warm_start_contact(const Contact& contact, std::span<SolverBody> bodies) noexcept {
    apply_impulse(bodies[contact.body_a], bodies[contact.body_b],
                  contact.normal * contact.normal_impulse + perpendicular(contact.normal) * contact.tangent_impulse);
}

inline void solve_contact(Contact& contact, std::span<SolverBody> bodies) noexcept {
    SolverBody& a = bodies[contact.body_a];
    SolverBody& b = bodies[contact.body_b];
    const core::Vec2 tangent = perpendicular(contact.normal);
    const float tangent_speed = dot(b.velocity - a.velocity, tangent);
    const float friction_limit = contact.friction * contact.normal_impulse;
    const float tangent_total =
        std::clamp(contact.tangent_impulse - tangent_speed * contact.mass, -friction_limit, friction_limit);
    const float tangent_delta = tangent_total - contact.tangent_impulse;
    contact.tangent_impulse = tangent_total;
    apply_impulse(a, b, tangent * tangent_delta);
    const float normal_speed = dot(b.velocity - a.velocity, contact.normal);
    const float normal_total = std::max(contact.normal_impulse + (contact.bias - normal_speed) * contact.mass, 0.0F);
    const float normal_delta = normal_total - contact.normal_impulse;
    contact.normal_impulse = normal_total;
    apply_impulse(a, b, contact.normal * normal_delta);
}

inline void integrate_body(SolverBody& body) noexcept {
    body.position.x += body.velocity.x * workloads::tick_seconds;
    body.position.y += body.velocity.y * workloads::tick_seconds;
}

inline float current_penetration(const Contact& contact, std::span<const SolverBody> bodies,
                                 std::span<const core::Vec2> start_positions) noexcept {
    const core::Vec2 moved_a = bodies[contact.body_a].position - start_positions[contact.body_a];
    const core::Vec2 moved_b = bodies[contact.body_b].position - start_positions[contact.body_b];
    return contact.penetration - dot(moved_b - moved_a, contact.normal);
}

inline void correct_position(const Contact& contact, std::span<SolverBody> bodies,
                             std::span<const core::Vec2> start_positions, const Settings& settings) noexcept {
    const float excess = current_penetration(contact, bodies, start_positions) - settings.penetration_slop;
    if (!(excess > 0.0F)) {
        return;
    }
    const float correction = std::min(settings.baumgarte * excess, settings.max_position_correction);
    const core::Vec2 push = contact.normal * (correction * contact.mass);
    SolverBody& a = bodies[contact.body_a];
    SolverBody& b = bodies[contact.body_b];
    a.position -= push * a.inverse_mass;
    b.position += push * b.inverse_mass;
}

inline void store_body_state(workloads::Position& position, workloads::Velocity& velocity,
                             const SolverBody& body) noexcept {
    position.x = body.position.x;
    position.y = body.position.y;
    velocity.x = body.velocity.x;
    velocity.y = body.velocity.y;
}

}
