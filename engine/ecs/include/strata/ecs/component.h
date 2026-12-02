#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "strata/ecs/type_key.h"

namespace strata::ecs {

using ComponentId = std::uint32_t;
using ResourceId = std::uint32_t;

inline constexpr std::uint32_t max_type_ids = 128;
inline constexpr std::uint32_t invalid_type_id = 0xffffffffU;
inline constexpr std::size_t max_component_alignment = 16;
inline constexpr std::size_t max_component_size = 2048;

namespace detail {

template <auto>
struct ConstantProbe {};

template <typename T>
constexpr bool every_byte_holds_value_bits() noexcept {
    const auto bytes = std::bit_cast<std::array<unsigned char, sizeof(T)>>(T{});
    std::size_t nonzero = 0;
    for (const unsigned char byte : bytes) {
        nonzero += byte != 0 ? 1U : 0U;
    }
    return nonzero <= sizeof(T);
}

}

template <typename T>
concept PlainData = std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T> &&
                    std::is_standard_layout_v<T> && std::is_default_constructible_v<T> &&
                    !std::is_polymorphic_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T> &&
                    alignof(T) <= max_component_alignment && sizeof(T) <= max_component_size;

template <typename T>
concept TagComponent = PlainData<T> && std::is_empty_v<T>;

template <typename T>
concept DataComponent = PlainData<T> && !std::is_empty_v<T> &&
                        requires { typename detail::ConstantProbe<detail::every_byte_holds_value_bits<T>()>; };

template <typename T>
concept Component = TagComponent<T> || DataComponent<T>;

struct TypeInfo {
    std::uint32_t size = 0;
    std::uint32_t alignment = 1;
    TypeKey key;
};

template <Component T>
constexpr TypeInfo type_info_of() noexcept {
    if constexpr (TagComponent<T>) {
        return TypeInfo{0, 1, type_key_of<T>()};
    } else {
        return TypeInfo{static_cast<std::uint32_t>(sizeof(T)), static_cast<std::uint32_t>(alignof(T)),
                        type_key_of<T>()};
    }
}

}
