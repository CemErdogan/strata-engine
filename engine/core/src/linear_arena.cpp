#include "strata/core/linear_arena.h"

#include <cstdint>

#include "strata/core/assertion.h"

namespace strata::core {

LinearArena::LinearArena(std::size_t capacity_bytes) : block_(capacity_bytes == 0 ? 1 : capacity_bytes, 64) {
    STRATA_ASSERT_MSG(block_.valid(), "linear arena backing allocation failed");
}

void* LinearArena::allocate(std::size_t size, std::size_t alignment) noexcept {
    STRATA_ASSERT(is_power_of_two(alignment));
    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(block_.data());
    const std::uintptr_t unaligned = base + offset_;
    const std::uintptr_t aligned = (unaligned + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
    const std::size_t padding = static_cast<std::size_t>(aligned - unaligned);
    if (padding > block_.size() - offset_ || size > block_.size() - offset_ - padding) {
        return nullptr;
    }
    offset_ += padding + size;
    if (offset_ > high_water_) {
        high_water_ = offset_;
    }
    return block_.data() + (offset_ - size);
}

void LinearArena::rewind(std::size_t marker) noexcept {
    STRATA_ASSERT(marker <= offset_);
    offset_ = marker;
}

}
