#pragma once

#include <array>
#include <cstddef>
#include <type_traits>

#include "strata/ecs/component.h"

namespace strata::ecs {

enum class TermAccess { read, write, with, without, changed };

template <DataComponent T>
struct Read {
    using component = T;
    static constexpr TermAccess access = TermAccess::read;
};

template <DataComponent T>
struct Write {
    using component = T;
    static constexpr TermAccess access = TermAccess::write;
};

template <Component T>
struct With {
    using component = T;
    static constexpr TermAccess access = TermAccess::with;
};

template <Component T>
struct Without {
    using component = T;
    static constexpr TermAccess access = TermAccess::without;
};

template <Component T>
struct Changed {
    using component = T;
    static constexpr TermAccess access = TermAccess::changed;
};

namespace detail {

template <typename Term>
constexpr bool term_has_column = Term::access == TermAccess::read || Term::access == TermAccess::write ||
                                 Term::access == TermAccess::changed;

template <typename T, typename... Terms>
constexpr std::size_t readable_term_index() noexcept {
    constexpr std::array<bool, sizeof...(Terms)> matches = {
        (std::is_same_v<typename Terms::component, T> &&
         (Terms::access == TermAccess::read || Terms::access == TermAccess::write))...};
    for (std::size_t index = 0; index < matches.size(); ++index) {
        if (matches[index]) {
            return index;
        }
    }
    return sizeof...(Terms);
}

template <typename T, typename... Terms>
constexpr std::size_t writable_term_index() noexcept {
    constexpr std::array<bool, sizeof...(Terms)> matches = {
        (std::is_same_v<typename Terms::component, T> && Terms::access == TermAccess::write)...};
    for (std::size_t index = 0; index < matches.size(); ++index) {
        if (matches[index]) {
            return index;
        }
    }
    return sizeof...(Terms);
}

}

}
