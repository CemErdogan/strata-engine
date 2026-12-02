#include "strata/ecs/snapshot_block_pool.h"

#include "strata/core/assertion.h"

namespace strata::ecs {
namespace {

constexpr std::size_t small_class_count = 4;
constexpr std::size_t smallest_class_bytes = 64;
constexpr std::size_t large_class_step = 1024;
constexpr std::size_t pool_chunks_per_slab = 16;

}

SnapshotBlockPool::SnapshotBlockPool() : chunks_(pool_chunks_per_slab) {}

std::uint32_t SnapshotBlockPool::size_class_for(std::size_t payload_bytes) noexcept {
    STRATA_ASSERT_MSG(payload_bytes > 0 && payload_bytes <= core::chunk_size_bytes,
                      "a snapshot block holds between 1 byte and one chunk");
    for (std::uint32_t size_class = 0; size_class < small_class_count; ++size_class) {
        if (payload_bytes <= size_class_bytes(size_class)) {
            return size_class;
        }
    }
    return static_cast<std::uint32_t>(small_class_count - 1 + (payload_bytes + large_class_step - 1) / large_class_step);
}

std::size_t SnapshotBlockPool::size_class_bytes(std::uint32_t size_class) noexcept {
    if (size_class < small_class_count) {
        return smallest_class_bytes << size_class;
    }
    return (size_class - small_class_count + 1) * large_class_step;
}

void SnapshotBlockPool::carve(std::uint32_t size_class) {
    std::byte* chunk = chunks_.allocate();
    STRATA_ASSERT_MSG(chunk != nullptr, "snapshot pool allocation failed");
    const std::size_t block_bytes = size_class_bytes(size_class);
    const std::size_t count = core::chunk_size_bytes / block_bytes;
    std::vector<std::uint32_t>& free_list = free_[size_class];
    for (std::size_t position = count; position > 0; --position) {
        free_list.push_back(static_cast<std::uint32_t>(blocks_.size()));
        blocks_.push_back(BlockRecord{chunk + (position - 1) * block_bytes, size_class, 0, 0});
    }
    stats_.free_blocks += count;
    stats_.reserved_bytes += core::chunk_size_bytes;
    ++stats_.carve_count;
}

std::uint32_t SnapshotBlockPool::acquire(std::size_t payload_bytes) {
    const std::uint32_t size_class = size_class_for(payload_bytes);
    if (free_[size_class].empty()) {
        carve(size_class);
    }
    const std::uint32_t block = free_[size_class].back();
    free_[size_class].pop_back();
    BlockRecord& record = blocks_[block];
    record.payload = static_cast<std::uint32_t>(payload_bytes);
    record.references = 1;
    --stats_.free_blocks;
    ++stats_.live_blocks;
    stats_.live_payload_bytes += payload_bytes;
    stats_.live_block_bytes += size_class_bytes(size_class);
    return block;
}

void SnapshotBlockPool::retain(std::uint32_t block) noexcept {
    STRATA_ASSERT(block < blocks_.size() && blocks_[block].references > 0);
    ++blocks_[block].references;
}

void SnapshotBlockPool::release(std::uint32_t block) noexcept {
    STRATA_ASSERT(block < blocks_.size() && blocks_[block].references > 0);
    BlockRecord& record = blocks_[block];
    --record.references;
    if (record.references > 0) {
        return;
    }
    stats_.live_payload_bytes -= record.payload;
    stats_.live_block_bytes -= size_class_bytes(record.size_class);
    --stats_.live_blocks;
    ++stats_.free_blocks;
    record.payload = 0;
    free_[record.size_class].push_back(block);
}

}
