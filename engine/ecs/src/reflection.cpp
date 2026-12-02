#include "strata/ecs/reflection.h"

#include <cstring>

#include "strata/core/assertion.h"

namespace strata::ecs {

void ReflectionTable::add(ComponentId component, std::string_view name, std::span<const FieldInfo> fields) {
    STRATA_ASSERT_MSG(find(component) == nullptr, "component reflected twice");
    ComponentReflection entry;
    entry.component = component;
    entry.name = name;
    entry.fields.assign(fields.begin(), fields.end());
    entries_.push_back(std::move(entry));
}

const ComponentReflection* ReflectionTable::find(ComponentId component) const noexcept {
    for (const ComponentReflection& entry : entries_) {
        if (entry.component == component) {
            return &entry;
        }
    }
    return nullptr;
}

std::uint64_t read_field_bits(const void* component_bytes, const FieldInfo& field) noexcept {
    std::uint64_t bits = 0;
    std::memcpy(&bits, static_cast<const std::byte*>(component_bytes) + field.offset, field_type_size(field.type));
    return bits;
}

void write_field_bits(void* component_bytes, const FieldInfo& field, std::uint64_t bits) noexcept {
    std::memcpy(static_cast<std::byte*>(component_bytes) + field.offset, &bits, field_type_size(field.type));
}

}
