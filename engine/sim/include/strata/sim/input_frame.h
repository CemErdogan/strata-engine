#pragma once

#include <cstdint>
#include <vector>

#include "strata/ecs/component.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/reflection.h"

namespace strata::sim {

struct ComponentEdit {
    ecs::Entity entity;
    ecs::ComponentId component = ecs::invalid_type_id;
    std::uint32_t offset = 0;
    ecs::FieldType type = ecs::FieldType::f32;
    std::uint64_t bits = 0;

    friend bool operator==(const ComponentEdit&, const ComponentEdit&) = default;
};

struct InputFrame {
    std::uint64_t tick = 0;
    std::vector<ComponentEdit> edits;

    bool empty() const noexcept { return edits.empty(); }
};

}
