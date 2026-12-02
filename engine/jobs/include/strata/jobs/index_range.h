#pragma once

#include <cstddef>

namespace strata::jobs {

struct IndexRange {
    std::size_t begin = 0;
    std::size_t end = 0;

    constexpr std::size_t size() const noexcept { return end > begin ? end - begin : 0; }
    constexpr bool empty() const noexcept { return end <= begin; }

    friend constexpr bool operator==(const IndexRange&, const IndexRange&) noexcept = default;
};

constexpr std::size_t leaf_count(IndexRange range, std::size_t grain) noexcept {
    const std::size_t length = range.size();
    return length / grain + (length % grain != 0 ? 1 : 0);
}

constexpr std::size_t leaf_index(IndexRange range, std::size_t grain, IndexRange leaf) noexcept {
    return (leaf.begin - range.begin) / grain;
}

constexpr IndexRange leaf_range(IndexRange range, std::size_t grain, std::size_t index) noexcept {
    const std::size_t begin = range.begin + index * grain;
    const std::size_t end = range.end - begin > grain ? begin + grain : range.end;
    return IndexRange{begin, end};
}

}
