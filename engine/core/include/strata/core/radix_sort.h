#pragma once

#include <cstdint>
#include <vector>

namespace strata::core {

struct KeyedIndex {
    std::uint64_t key = 0;
    std::uint32_t index = 0;
    std::uint32_t spare = 0;
};

inline constexpr std::uint32_t radix_digit_bits = 11;

std::uint32_t radix_pass_count(std::uint64_t largest_key) noexcept;
void radix_sort_by_key(std::vector<KeyedIndex>& items, std::vector<KeyedIndex>& scratch);

}
