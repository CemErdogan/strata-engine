#pragma once

#include <cstdint>
#include <span>

#include "strata/ecs/archetype.h"
#include "strata/ecs/component.h"
#include "strata/ecs/world.h"

namespace strata::ecs {

template <DataComponent T>
std::span<const T> read_column(const World& world, const Archetype& archetype, std::uint32_t chunk) noexcept {
    const ComponentId id = world.components().find<T>();
    if (id == invalid_type_id) {
        return {};
    }
    const std::uint32_t column = archetype.column_of(id);
    if (column == no_column) {
        return {};
    }
    return {reinterpret_cast<const T*>(archetype.column_data(chunk, column)), archetype.chunk_size(chunk)};
}

}
