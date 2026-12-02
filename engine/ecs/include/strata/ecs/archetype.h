#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "strata/core/chunk_allocator.h"
#include "strata/core/hash_map.h"
#include "strata/ecs/component.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/type_mask.h"
#include "strata/ecs/type_registry.h"

namespace strata::ecs {

inline constexpr std::uint32_t entity_column = 0;
inline constexpr std::uint32_t no_column = 0xffffffffU;

struct RowLocation {
    std::uint32_t chunk = 0;
    std::uint32_t row = 0;
};

class World;
class SnapshotRing;

class Archetype {
public:
    Archetype(std::uint32_t index, std::span<const ComponentId> sorted_ids, const TypeRegistry& components);

    Archetype(const Archetype&) = delete;
    Archetype& operator=(const Archetype&) = delete;

    std::uint32_t index() const noexcept { return index_; }
    std::span<const ComponentId> component_ids() const noexcept { return component_ids_; }
    const TypeMask& mask() const noexcept { return mask_; }

    std::uint32_t column_count() const noexcept { return static_cast<std::uint32_t>(column_sizes_.size()); }
    std::uint32_t column_of(ComponentId id) const noexcept;
    std::uint32_t column_size(std::uint32_t column) const noexcept { return column_sizes_[column]; }
    std::uint32_t row_bytes() const noexcept { return row_bytes_; }

    std::uint32_t chunk_capacity() const noexcept { return chunk_capacity_; }
    std::uint32_t chunk_count() const noexcept { return static_cast<std::uint32_t>(chunks_.size()); }
    std::uint32_t chunk_size(std::uint32_t chunk) const noexcept { return chunks_[chunk].count; }
    std::size_t entity_count() const noexcept { return entity_count_; }

    const std::byte* column_data(std::uint32_t chunk, std::uint32_t column) const noexcept {
        return chunks_[chunk].data + column_offsets_[column];
    }
    std::byte* column_data_for_write(std::uint32_t chunk, std::uint32_t column, std::uint64_t version) noexcept {
        mark_column_written(chunk, column, version);
        return chunks_[chunk].data + column_offsets_[column];
    }

    std::span<const Entity> entities(std::uint32_t chunk) const noexcept {
        return {reinterpret_cast<const Entity*>(column_data(chunk, entity_column)), chunks_[chunk].count};
    }

    std::uint64_t column_version(std::uint32_t chunk, std::uint32_t column) const noexcept {
        return column_versions_[static_cast<std::size_t>(chunk) * column_count() + column];
    }
    void mark_column_written(std::uint32_t chunk, std::uint32_t column, std::uint64_t version) noexcept {
        column_versions_[static_cast<std::size_t>(chunk) * column_count() + column] = version;
    }

private:
    friend class World;
    friend class SnapshotRing;
class SnapshotRing;

    struct ChunkRecord {
        std::byte* data = nullptr;
        std::uint32_t count = 0;
    };

    RowLocation append_row(Entity entity, core::ChunkAllocator& allocator, std::uint64_t version);
    Entity remove_row(RowLocation location, core::ChunkAllocator& allocator, std::uint64_t version);
    void mark_chunk_written(std::uint32_t chunk, std::uint32_t first_column, std::uint64_t version) noexcept;
    void release_all_chunks(core::ChunkAllocator& allocator) noexcept;
    void restore_chunk_count(std::uint32_t chunk_count, core::ChunkAllocator& allocator);
    std::byte* element(RowLocation location, std::uint32_t column) noexcept {
        return chunks_[location.chunk].data + column_offsets_[column] +
               static_cast<std::size_t>(location.row) * column_sizes_[column];
    }
    const std::byte* element(RowLocation location, std::uint32_t column) const noexcept {
        return chunks_[location.chunk].data + column_offsets_[column] +
               static_cast<std::size_t>(location.row) * column_sizes_[column];
    }

    std::uint32_t index_;
    std::vector<ComponentId> component_ids_;
    TypeMask mask_;
    std::array<std::uint8_t, max_type_ids> column_by_component_{};
    std::vector<std::uint32_t> column_sizes_;
    std::vector<std::uint32_t> column_offsets_;
    std::uint32_t row_bytes_ = 0;
    std::uint32_t chunk_capacity_ = 0;
    std::vector<ChunkRecord> chunks_;
    std::vector<std::uint64_t> column_versions_;
    std::size_t entity_count_ = 0;
    core::HashMap<ComponentId, std::uint32_t> add_edges_;
    core::HashMap<ComponentId, std::uint32_t> remove_edges_;
};

}
