#include "physics_debug_model.h"

#include <algorithm>
#include <vector>

#include "strata/sim/physics_debug.h"
#include "strata/sim/physics_kernels.h"

namespace strata::studio {
namespace {

constexpr render::Rgba cell_color{70, 130, 190, 150};
constexpr render::Rgba dynamic_bounds_color{120, 214, 132, 230};
constexpr render::Rgba static_bounds_color{176, 176, 190, 230};
constexpr render::Rgba contact_point_color{255, 84, 64, 255};
constexpr render::Rgba contact_normal_color{255, 214, 70, 255};
constexpr render::Rgba velocity_color{96, 214, 255, 255};
constexpr float contact_cross_half_size = 0.2F;
constexpr float contact_arrow_minimum = 0.35F;
constexpr float contact_arrow_range = 1.4F;
constexpr float velocity_seconds = 0.12F;
constexpr float velocity_minimum_speed = 0.05F;

render::Point2 to_point(core::Vec2 value) {
    return render::Point2{value.x, value.y};
}

void add_cells(const std::vector<sim::GridCellView>& cells, render::DebugOverlay& overlay) {
    for (const sim::GridCellView& cell : cells) {
        overlay.add_rectangle(to_point(cell.min), to_point(cell.max), cell_color);
    }
}

void add_bounds(const ecs::World& world, render::DebugOverlay& overlay) {
    std::vector<sim::BodyBoundsView> bounds;
    sim::collect_body_bounds(world, bounds);
    for (const sim::BodyBoundsView& body : bounds) {
        overlay.add_rectangle(render::Point2{body.center.x - body.half.x, body.center.y - body.half.y},
                              render::Point2{body.center.x + body.half.x, body.center.y + body.half.y},
                              body.is_static ? static_bounds_color : dynamic_bounds_color);
    }
}

void add_contacts(const std::vector<sim::ContactView>& contacts, float max_impulse, render::DebugOverlay& overlay) {
    for (const sim::ContactView& contact : contacts) {
        const float share = max_impulse > 0.0F ? contact.normal_impulse / max_impulse : 0.0F;
        const float length = contact_arrow_minimum + contact_arrow_range * share;
        const render::Point2 point = to_point(contact.point);
        overlay.add_cross(point, contact_cross_half_size, contact_point_color);
        overlay.add_line(point, render::Point2{point.x + contact.normal.x * length, point.y + contact.normal.y * length},
                         contact_normal_color);
    }
}

void add_velocities(const ecs::World& world, render::DebugOverlay& overlay) {
    std::vector<sim::BodyVelocityView> velocities;
    sim::collect_body_velocities(world, velocities);
    const float minimum_squared = velocity_minimum_speed * velocity_minimum_speed;
    for (const sim::BodyVelocityView& body : velocities) {
        if (core::dot(body.velocity, body.velocity) < minimum_squared) {
            continue;
        }
        overlay.add_arrow(to_point(body.position),
                          render::Point2{body.position.x + body.velocity.x * velocity_seconds,
                                         body.position.y + body.velocity.y * velocity_seconds},
                          velocity_color);
    }
}

}

void build_physics_debug_view(const sim::SceneState& state, const PhysicsDebugToggles& toggles, PhysicsDebugView& out) {
    out.counts = PhysicsDebugCounts{};
    out.overlay.clear();
    if (!state.simulation) {
        return;
    }
    const sim::physics::PhysicsFrame* frame = sim::scene_physics_frame(*state.simulation);
    if (frame == nullptr) {
        return;
    }
    out.counts.available = true;
    out.counts.body_count = frame->body_count();
    for (const sim::physics::SolverBody& body : frame->bodies()) {
        if (sim::physics::is_dynamic(body)) {
            ++out.counts.dynamic_body_count;
        }
    }
    std::vector<sim::GridCellView> cells;
    sim::collect_occupied_grid_cells(*frame, cells);
    out.counts.occupied_cells = cells.size();
    std::vector<sim::ContactView> contacts;
    sim::collect_contacts(*frame, contacts);
    out.counts.contact_count = contacts.size();
    for (const sim::ContactView& contact : contacts) {
        out.counts.max_normal_impulse = std::max(out.counts.max_normal_impulse, contact.normal_impulse);
    }
    if (toggles.grid_cells) {
        add_cells(cells, out.overlay);
    }
    if (toggles.bounds) {
        add_bounds(state.simulation->world(), out.overlay);
    }
    if (toggles.contacts) {
        add_contacts(contacts, out.counts.max_normal_impulse, out.overlay);
    }
    if (toggles.velocities) {
        add_velocities(state.simulation->world(), out.overlay);
    }
}

}
