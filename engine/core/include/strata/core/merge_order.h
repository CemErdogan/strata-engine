#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>

#include "strata/core/build_config.h"
#include "strata/core/radix_sort.h"

namespace strata::core {

enum class MergeOrder : std::uint8_t { canonical, completion };

inline constexpr MergeOrder build_merge_order =
    build_config::ordered_merge ? MergeOrder::canonical : MergeOrder::completion;

constexpr const char* merge_order_name(MergeOrder order) noexcept {
    return order == MergeOrder::canonical ? "ordered" : "unordered";
}

enum class ContactOrder : std::uint8_t { pair, cell };

inline constexpr ContactOrder build_contact_order =
    build_config::cell_contact_order ? ContactOrder::cell : ContactOrder::pair;

constexpr const char* contact_order_name(ContactOrder order) noexcept {
    return order == ContactOrder::cell ? "cell" : "pair";
}

template <MergeOrder order = build_merge_order, typename Range, typename Less>
void sort_into_canonical_order(Range& range, Less&& less) {
    if constexpr (order == MergeOrder::canonical) {
        std::sort(std::begin(range), std::end(range), std::forward<Less>(less));
    }
}

template <MergeOrder order = build_merge_order>
void radix_sort_into_canonical_order(std::vector<KeyedIndex>& items, std::vector<KeyedIndex>& scratch) {
    if constexpr (order == MergeOrder::canonical) {
        radix_sort_by_key(items, scratch);
    }
}

}
