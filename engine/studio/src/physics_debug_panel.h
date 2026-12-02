#pragma once

#include "physics_debug_model.h"

namespace strata::studio {

class PhysicsDebugPanel {
public:
    void draw(bool* open, const PhysicsDebugView& view);

    const PhysicsDebugToggles& toggles() const noexcept { return toggles_; }
    void set_toggles(const PhysicsDebugToggles& toggles) noexcept { toggles_ = toggles; }

private:
    PhysicsDebugToggles toggles_;
};

}
