#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "strata/ecs/component.h"

namespace strata::ecs {

struct ArchetypeStats {
    std::uint32_t index = 0;
    std::span<const ComponentId> component_ids;
    std::size_t entity_count = 0;
    std::uint32_t chunk_count = 0;
    std::uint32_t chunk_capacity = 0;
    std::uint32_t bytes_per_entity = 0;
    double fill_ratio = 0.0;
};

}
