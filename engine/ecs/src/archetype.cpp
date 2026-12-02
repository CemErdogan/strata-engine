#include "strata/ecs/archetype.h"

#include <cstring>

#include "strata/core/aligned_block.h"
#include "strata/core/assertion.h"

namespace strata::ecs {
namespace {

constexpr std::uint8_t absent_column = 0xffU;

std::size_t layout_bytes(std::span<const std::uint32_t> sizes, std::span<const std::uint32_t> alignments,
                         std::uint32_t capacity) noexcept {
    std::size_t offset = 0;
    for (std::size_t column = 0; column < sizes.size(); ++column) {
        offset = core::align_up(offset, alignments[column]);
        offset += static_cast<std::size_t>(sizes[column]) * capacity;
    }
    return offset;
}

}

Archetype::Archetype(std::uint32_t index, std::span<const ComponentId> sorted_ids, const TypeRegistry& components)
    : index_(index), component_ids_(sorted_ids.begin(), sorted_ids.end()) {
    column_by_component_.fill(absent_column);
    std::vector<std::uint32_t> alignments;
    column_sizes_.push_back(static_cast<std::uint32_t>(sizeof(Entity)));
    alignments.push_back(static_cast<std::uint32_t>(alignof(Entity)));
    for (std::size_t position = 0; position < component_ids_.size(); ++position) {
        const ComponentId id = component_ids_[position];
        STRATA_ASSERT(position == 0 || component_ids_[position - 1] < id);
        const TypeInfo& info = components.info(id);
        mask_.set(id);
        column_by_component_[id] = static_cast<std::uint8_t>(column_sizes_.size());
        column_sizes_.push_back(info.size);
        alignments.push_back(info.alignment);
    }
    for (const std::uint32_t size : column_sizes_) {
        row_bytes_ += size;
    }
    std::uint32_t capacity = static_cast<std::uint32_t>(core::chunk_size_bytes / row_bytes_);
    while (capacity > 0 && layout_bytes(column_sizes_, alignments, capacity) > core::chunk_size_bytes) {
        --capacity;
    }
    STRATA_ASSERT_MSG(capacity > 0, "an entity of this archetype does not fit in one chunk");
    chunk_capacity_ = capacity;
    std::size_t offset = 0;
    for (std::size_t column = 0; column < column_sizes_.size(); ++column) {
        offset = core::align_up(offset, alignments[column]);
        column_offsets_.push_back(static_cast<std::uint32_t>(offset));
        offset += static_cast<std::size_t>(column_sizes_[column]) * capacity;
    }
}

std::uint32_t Archetype::column_of(ComponentId id) const noexcept {
    if (id >= max_type_ids || column_by_component_[id] == absent_column) {
        return no_column;
    }
    return column_by_component_[id];
}

void Archetype::mark_chunk_written(std::uint32_t chunk, std::uint32_t first_column, std::uint64_t version) noexcept {
    for (std::uint32_t column = first_column; column < column_count(); ++column) {
        mark_column_written(chunk, column, version);
    }
}

RowLocation Archetype::append_row(Entity entity, core::ChunkAllocator& allocator, std::uint64_t version) {
    if (chunks_.empty() || chunks_.back().count == chunk_capacity_) {
        std::byte* data = allocator.allocate();
        STRATA_ASSERT_MSG(data != nullptr, "chunk allocation failed");
        chunks_.push_back(ChunkRecord{data, 0});
        column_versions_.resize(column_versions_.size() + column_count(), version);
    }
    const std::uint32_t chunk = static_cast<std::uint32_t>(chunks_.size() - 1);
    const RowLocation location{chunk, chunks_[chunk].count};
    ++chunks_[chunk].count;
    ++entity_count_;
    std::memcpy(element(location, entity_column), &entity, sizeof(Entity));
    mark_chunk_written(chunk, entity_column, version);
    return location;
}

Entity Archetype::remove_row(RowLocation location, core::ChunkAllocator& allocator, std::uint64_t version) {
    STRATA_ASSERT(location.chunk < chunks_.size() && location.row < chunks_[location.chunk].count);
    const std::uint32_t last_chunk = static_cast<std::uint32_t>(chunks_.size() - 1);
    const RowLocation last{last_chunk, chunks_[last_chunk].count - 1};
    Entity moved = null_entity;
    if (location.chunk != last.chunk || location.row != last.row) {
        for (std::uint32_t column = 0; column < column_count(); ++column) {
            if (column_sizes_[column] > 0) {
                std::memcpy(element(location, column), element(last, column), column_sizes_[column]);
            }
        }
        std::memcpy(&moved, element(location, entity_column), sizeof(Entity));
        mark_chunk_written(location.chunk, entity_column, version);
    }
    --chunks_[last_chunk].count;
    --entity_count_;
    mark_chunk_written(last_chunk, entity_column, version);
    if (chunks_[last_chunk].count == 0) {
        allocator.release(chunks_[last_chunk].data);
        chunks_.pop_back();
        column_versions_.resize(column_versions_.size() - column_count());
    }
    return moved;
}

void Archetype::release_all_chunks(core::ChunkAllocator& allocator) noexcept {
    for (const ChunkRecord& chunk : chunks_) {
        allocator.release(chunk.data);
    }
    chunks_.clear();
    column_versions_.clear();
    entity_count_ = 0;
}

void Archetype::restore_chunk_count(std::uint32_t chunk_count, core::ChunkAllocator& allocator) {
    while (chunks_.size() > chunk_count) {
        allocator.release(chunks_.back().data);
        chunks_.pop_back();
    }
    while (chunks_.size() < chunk_count) {
        std::byte* data = allocator.allocate();
        STRATA_ASSERT_MSG(data != nullptr, "chunk allocation failed during restore");
        chunks_.push_back(ChunkRecord{data, 0});
    }
    column_versions_.resize(static_cast<std::size_t>(chunk_count) * column_count(), 0);
}

}
