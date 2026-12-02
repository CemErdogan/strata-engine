#pragma once

#include <cstdint>
#include <string_view>

namespace strata::ecs {

struct TypeKey {
    std::uint64_t hash = 0;
    std::string_view name;
};

namespace detail {

template <typename T>
constexpr std::string_view pretty_signature() noexcept {
    return __PRETTY_FUNCTION__;
}

constexpr std::string_view type_name_from_signature(std::string_view signature) noexcept {
    constexpr std::string_view marker = "T = ";
    const std::size_t start = signature.find(marker);
    const std::size_t end = signature.rfind(']');
    if (start == std::string_view::npos || end == std::string_view::npos || end <= start + marker.size()) {
        return signature;
    }
    return signature.substr(start + marker.size(), end - start - marker.size());
}

constexpr std::uint64_t fnv1a64(std::string_view text) noexcept {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char character : text) {
        hash ^= static_cast<std::uint8_t>(character);
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

}

template <typename T>
constexpr TypeKey type_key_of() noexcept {
    constexpr std::string_view name = detail::type_name_from_signature(detail::pretty_signature<T>());
    return TypeKey{detail::fnv1a64(name), name};
}

}
