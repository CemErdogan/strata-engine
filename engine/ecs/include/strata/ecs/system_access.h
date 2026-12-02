#pragma once

#include "strata/ecs/type_mask.h"

namespace strata::ecs {

struct SystemAccess {
    TypeMask component_reads;
    TypeMask component_writes;
    TypeMask resource_reads;
    TypeMask resource_writes;
    bool records_commands = false;

    TypeMask conflicting_components(const SystemAccess& other) const noexcept {
        TypeMask conflicts = component_writes.intersection(other.component_writes);
        conflicts |= component_writes.intersection(other.component_reads);
        conflicts |= other.component_writes.intersection(component_reads);
        return conflicts;
    }

    TypeMask conflicting_resources(const SystemAccess& other) const noexcept {
        TypeMask conflicts = resource_writes.intersection(other.resource_writes);
        conflicts |= resource_writes.intersection(other.resource_reads);
        conflicts |= other.resource_writes.intersection(resource_reads);
        return conflicts;
    }

    bool conflicts_with(const SystemAccess& other) const noexcept {
        return !conflicting_components(other).empty() || !conflicting_resources(other).empty();
    }
};

}
