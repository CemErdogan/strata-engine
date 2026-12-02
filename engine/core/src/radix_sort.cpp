#include "strata/core/radix_sort.h"

#include <array>
#include <bit>
#include <cstddef>
#include <utility>

namespace strata::core {
namespace {

constexpr std::size_t radix_bucket_count = std::size_t{1} << radix_digit_bits;
constexpr std::uint64_t radix_digit_mask = radix_bucket_count - 1;

void scatter_by_digit(const std::vector<KeyedIndex>& source, std::vector<KeyedIndex>& target, std::uint32_t shift) {
    std::array<std::uint32_t, radix_bucket_count> starts{};
    for (const KeyedIndex& item : source) {
        ++starts[(item.key >> shift) & radix_digit_mask];
    }
    std::uint32_t next = 0;
    for (std::uint32_t& start : starts) {
        const std::uint32_t count = start;
        start = next;
        next += count;
    }
    for (const KeyedIndex& item : source) {
        target[starts[(item.key >> shift) & radix_digit_mask]++] = item;
    }
}

}

std::uint32_t radix_pass_count(std::uint64_t largest_key) noexcept {
    const auto bits = static_cast<std::uint32_t>(std::bit_width(largest_key));
    return (bits + radix_digit_bits - 1) / radix_digit_bits;
}

void radix_sort_by_key(std::vector<KeyedIndex>& items, std::vector<KeyedIndex>& scratch) {
    std::uint64_t largest = 0;
    for (const KeyedIndex& item : items) {
        largest = item.key > largest ? item.key : largest;
    }
    const std::uint32_t passes = radix_pass_count(largest);
    scratch.resize(items.size());
    for (std::uint32_t pass = 0; pass < passes; ++pass) {
        scatter_by_digit(items, scratch, pass * radix_digit_bits);
        std::swap(items, scratch);
    }
}

}
