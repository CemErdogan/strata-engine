#pragma once

#include <cstdint>
#include <type_traits>

#include "strata/core/integer_mix.h"

namespace strata::core {

template <typename Key>
struct DefaultHash {
    static_assert(std::is_integral_v<Key> || std::is_enum_v<Key>,
                  "provide an explicit hasher for non-integral keys");

    constexpr std::uint64_t operator()(Key key) const noexcept {
        return mix64(static_cast<std::uint64_t>(key));
    }
};

}
