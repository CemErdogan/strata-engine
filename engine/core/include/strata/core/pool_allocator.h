#pragma once

#include <cstddef>
#include <cstdint>

#include "strata/core/aligned_block.h"

namespace strata::core {

class PoolAllocator {
public:
    PoolAllocator(std::size_t block_size, std::size_t block_alignment, std::size_t block_count);

    void* allocate() noexcept;
    void deallocate(void* block) noexcept;

    bool owns(const void* pointer) const noexcept;

    std::size_t block_size() const noexcept { return stride_; }
    std::size_t capacity() const noexcept { return block_count_; }
    std::size_t live_count() const noexcept { return live_; }
    bool full() const noexcept { return live_ == block_count_; }

private:
    static constexpr std::uint32_t no_block = 0xffffffffU;

    std::byte* block_at(std::uint32_t index) const noexcept;
    std::uint32_t read_next(std::uint32_t index) const noexcept;
    void write_next(std::uint32_t index, std::uint32_t next) noexcept;

    AlignedBlock storage_;
    std::size_t stride_ = 0;
    std::size_t block_count_ = 0;
    std::size_t live_ = 0;
    std::uint32_t free_head_ = no_block;
};

}
