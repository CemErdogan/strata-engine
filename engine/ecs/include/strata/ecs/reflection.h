#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include "strata/ecs/component.h"

namespace strata::ecs {

enum class FieldType : std::uint8_t { f32, u8, u32, u64, i32 };

constexpr std::uint32_t field_type_size(FieldType type) noexcept {
    switch (type) {
    case FieldType::f32:
    case FieldType::u32:
    case FieldType::i32:
        return 4;
    case FieldType::u8:
        return 1;
    case FieldType::u64:
        return 8;
    }
    return 0;
}

constexpr std::string_view field_type_name(FieldType type) noexcept {
    switch (type) {
    case FieldType::f32:
        return "f32";
    case FieldType::u8:
        return "u8";
    case FieldType::u32:
        return "u32";
    case FieldType::u64:
        return "u64";
    case FieldType::i32:
        return "i32";
    }
    return "?";
}

template <typename T>
constexpr FieldType field_type_of() noexcept {
    if constexpr (std::is_same_v<T, float>) {
        return FieldType::f32;
    } else if constexpr (std::is_same_v<T, std::uint8_t>) {
        return FieldType::u8;
    } else if constexpr (std::is_same_v<T, std::uint32_t>) {
        return FieldType::u32;
    } else if constexpr (std::is_same_v<T, std::uint64_t>) {
        return FieldType::u64;
    } else {
        static_assert(std::is_same_v<T, std::int32_t>, "field type is not reflectable");
        return FieldType::i32;
    }
}

struct FieldInfo {
    std::string_view name;
    FieldType type = FieldType::f32;
    std::uint32_t offset = 0;
};

#define STRATA_FIELD(Type, member)                                                                           \
    ::strata::ecs::FieldInfo {                                                                               \
        #member, ::strata::ecs::field_type_of<decltype(Type::member)>(),                                     \
            static_cast<std::uint32_t>(offsetof(Type, member))                                               \
    }

struct ComponentReflection {
    ComponentId component = invalid_type_id;
    std::string_view name;
    std::vector<FieldInfo> fields;
};

class ReflectionTable {
public:
    void add(ComponentId component, std::string_view name, std::span<const FieldInfo> fields);
    const ComponentReflection* find(ComponentId component) const noexcept;
    std::span<const ComponentReflection> all() const noexcept { return entries_; }

private:
    std::vector<ComponentReflection> entries_;
};

std::uint64_t read_field_bits(const void* component_bytes, const FieldInfo& field) noexcept;
void write_field_bits(void* component_bytes, const FieldInfo& field, std::uint64_t bits) noexcept;

}
