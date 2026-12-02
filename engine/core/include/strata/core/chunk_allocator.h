#pragma once

#include <cstddef>
#include <vector>

#include "strata/core/aligned_block.h"

namespace strata::core {

inline constexpr std::size_t chunk_size_bytes = 16 * 1024;

class ChunkAllocator {
public:
    explicit ChunkAllocator(std::size_t chunks_per_slab = 64, std::size_t max_chunks = 0);

    std::byte* allocate() noexcept;
    void release(std::byte* chunk) noexcept;

    bool owns(const std::byte* pointer) const noexcept;

    std::size_t live_chunks() const noexcept { return live_; }
    std::size_t free_chunks() const noexcept { return total_ - live_; }
    std::size_t total_chunks() const noexcept { return total_; }
    std::size_t slab_count() const noexcept { return slabs_.size(); }

private:
    struct FreeNode {
        FreeNode* next;
    };

    bool grow() noexcept;

    std::vector<AlignedBlock> slabs_;
    FreeNode* free_head_ = nullptr;
    std::size_t chunks_per_slab_;
    std::size_t max_chunks_;
    std::size_t total_ = 0;
    std::size_t live_ = 0;
};

}
