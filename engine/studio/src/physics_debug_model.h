#pragma once

#include <cstddef>

#include "strata/render/debug_overlay.h"
#include "strata/sim/scene.h"

namespace strata::studio {

struct PhysicsDebugToggles {
    bool grid_cells = false;
    bool bounds = false;
    bool contacts = false;
    bool velocities = false;

    bool any() const noexcept { return grid_cells || bounds || contacts || velocities; }
};

struct PhysicsDebugCounts {
    bool available = false;
    std::size_t body_count = 0;
    std::size_t dynamic_body_count = 0;
    std::size_t contact_count = 0;
    std::size_t occupied_cells = 0;
    float max_normal_impulse = 0.0F;
};

struct PhysicsDebugView {
    PhysicsDebugCounts counts;
    render::DebugOverlay overlay;
};

void build_physics_debug_view(const sim::SceneState& state, const PhysicsDebugToggles& toggles, PhysicsDebugView& out);

}
