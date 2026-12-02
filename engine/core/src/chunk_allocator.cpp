#include "strata/core/chunk_allocator.h"

#include <cstdint>
#include <new>
#include <utility>

#include "strata/core/assertion.h"

namespace strata::core {

ChunkAllocator::ChunkAllocator(std::size_t chunks_per_slab, std::size_t max_chunks)
    : chunks_per_slab_(chunks_per_slab == 0 ? 1 : chunks_per_slab), max_chunks_(max_chunks) {}

bool ChunkAllocator::grow() noexcept {
    std::size_t count = chunks_per_slab_;
    if (max_chunks_ != 0) {
        if (total_ >= max_chunks_) {
            return false;
        }
        if (count > max_chunks_ - total_) {
            count = max_chunks_ - total_;
        }
    }
    AlignedBlock slab(count * chunk_size_bytes, chunk_size_bytes);
    if (!slab.valid()) {
        return false;
    }
    std::byte* base = slab.data();
    slabs_.push_back(std::move(slab));
    for (std::size_t index = count; index > 0; --index) {
        FreeNode* node = ::new (static_cast<void*>(base + (index - 1) * chunk_size_bytes)) FreeNode{free_head_};
        free_head_ = node;
    }
    total_ += count;
    return true;
}

std::byte* ChunkAllocator::allocate() noexcept {
    if (free_head_ == nullptr && !grow()) {
        return nullptr;
    }
    FreeNode* node = free_head_;
    free_head_ = node->next;
    ++live_;
    return reinterpret_cast<std::byte*>(node);
}

bool ChunkAllocator::owns(const std::byte* pointer) const noexcept {
    for (const AlignedBlock& slab : slabs_) {
        if (pointer >= slab.data() && pointer < slab.data() + slab.size()) {
            return static_cast<std::size_t>(pointer - slab.data()) % chunk_size_bytes == 0;
        }
    }
    return false;
}

void ChunkAllocator::release(std::byte* chunk) noexcept {
    STRATA_ASSERT_MSG(reinterpret_cast<std::uintptr_t>(chunk) % chunk_size_bytes == 0,
                      "released pointer is not chunk aligned");
    STRATA_ASSERT_MSG(live_ > 0, "chunk release with no live chunks");
    FreeNode* node = ::new (static_cast<void*>(chunk)) FreeNode{free_head_};
    free_head_ = node;
    --live_;
}

}
