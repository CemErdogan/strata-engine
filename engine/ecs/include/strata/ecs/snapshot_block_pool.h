#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "strata/core/chunk_allocator.h"

namespace strata::ecs {

inline constexpr std::uint32_t no_snapshot_block = 0xffffffffU;
inline constexpr std::uint32_t snapshot_size_class_count = 20;

struct SnapshotPoolStats {
    std::size_t live_blocks = 0;
    std::size_t free_blocks = 0;
    std::size_t live_payload_bytes = 0;
    std::size_t live_block_bytes = 0;
    std::size_t reserved_bytes = 0;
    std::size_t carve_count = 0;
};

class SnapshotBlockPool {
public:
    SnapshotBlockPool();

    SnapshotBlockPool(const SnapshotBlockPool&) = delete;
    SnapshotBlockPool& operator=(const SnapshotBlockPool&) = delete;

    std::uint32_t acquire(std::size_t payload_bytes);
    void retain(std::uint32_t block) noexcept;
    void release(std::uint32_t block) noexcept;

    std::byte* data(std::uint32_t block) noexcept { return blocks_[block].data; }
    const std::byte* data(std::uint32_t block) const noexcept { return blocks_[block].data; }
    std::uint32_t payload_bytes(std::uint32_t block) const noexcept { return blocks_[block].payload; }
    std::uint32_t references(std::uint32_t block) const noexcept { return blocks_[block].references; }
    SnapshotPoolStats stats() const noexcept { return stats_; }

    static std::uint32_t size_class_for(std::size_t payload_bytes) noexcept;
    static std::size_t size_class_bytes(std::uint32_t size_class) noexcept;

private:
    struct BlockRecord {
        std::byte* data = nullptr;
        std::uint32_t size_class = 0;
        std::uint32_t payload = 0;
        std::uint32_t references = 0;
    };

    void carve(std::uint32_t size_class);

    core::ChunkAllocator chunks_;
    std::vector<BlockRecord> blocks_;
    std::array<std::vector<std::uint32_t>, snapshot_size_class_count> free_;
    SnapshotPoolStats stats_;
};

}
