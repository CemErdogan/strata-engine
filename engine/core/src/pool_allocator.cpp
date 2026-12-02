#include "strata/core/pool_allocator.h"

#include <cstring>

#include "strata/core/assertion.h"

namespace strata::core {

PoolAllocator::PoolAllocator(std::size_t block_size, std::size_t block_alignment,
                             std::size_t block_count)
    : block_count_(block_count) {
    STRATA_ASSERT(block_count > 0 && block_count < no_block);
    STRATA_ASSERT(is_power_of_two(block_alignment));
    const std::size_t minimum = block_size < sizeof(std::uint32_t) ? sizeof(std::uint32_t) : block_size;
    stride_ = align_up(minimum, block_alignment);
    storage_ = AlignedBlock(stride_ * block_count, block_alignment);
    STRATA_ASSERT_MSG(storage_.valid(), "pool backing allocation failed");
    for (std::size_t index = 0; index < block_count; ++index) {
        const std::uint32_t next =
            index + 1 < block_count ? static_cast<std::uint32_t>(index + 1) : no_block;
        write_next(static_cast<std::uint32_t>(index), next);
    }
    free_head_ = 0;
}

std::byte* PoolAllocator::block_at(std::uint32_t index) const noexcept {
    return storage_.data() + static_cast<std::size_t>(index) * stride_;
}

std::uint32_t PoolAllocator::read_next(std::uint32_t index) const noexcept {
    std::uint32_t next = 0;
    std::memcpy(&next, block_at(index), sizeof(next));
    return next;
}

void PoolAllocator::write_next(std::uint32_t index, std::uint32_t next) noexcept {
    std::memcpy(block_at(index), &next, sizeof(next));
}

void* PoolAllocator::allocate() noexcept {
    if (free_head_ == no_block) {
        return nullptr;
    }
    const std::uint32_t index = free_head_;
    free_head_ = read_next(index);
    ++live_;
    return block_at(index);
}

bool PoolAllocator::owns(const void* pointer) const noexcept {
    const std::byte* bytes = static_cast<const std::byte*>(pointer);
    if (bytes < storage_.data() || bytes >= storage_.data() + stride_ * block_count_) {
        return false;
    }
    return static_cast<std::size_t>(bytes - storage_.data()) % stride_ == 0;
}

void PoolAllocator::deallocate(void* block) noexcept {
    STRATA_ASSERT_MSG(owns(block), "pointer does not belong to this pool");
    STRATA_ASSERT_MSG(live_ > 0, "pool deallocate with no live blocks");
    const std::uint32_t index = static_cast<std::uint32_t>(
        static_cast<std::size_t>(static_cast<std::byte*>(block) - storage_.data()) / stride_);
    write_next(index, free_head_);
    free_head_ = index;
    --live_;
}

}
