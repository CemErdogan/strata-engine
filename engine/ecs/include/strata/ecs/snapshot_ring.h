#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "strata/ecs/snapshot_block_pool.h"

namespace strata::ecs {

class World;
class Scheduler;

enum class SnapshotMode : std::uint8_t { full, dirty };

std::string_view snapshot_mode_name(SnapshotMode mode) noexcept;
std::optional<SnapshotMode> parse_snapshot_mode(std::string_view text) noexcept;

struct SnapshotSlotStats {
    std::uint64_t tick = 0;
    std::uint32_t archetypes = 0;
    std::uint32_t chunks = 0;
    std::uint32_t dirty_chunks = 0;
    std::uint32_t copied_columns = 0;
    std::uint32_t referenced_columns = 0;
    std::uint32_t copied_pages = 0;
    std::uint32_t referenced_pages = 0;
    std::size_t copied_column_bytes = 0;
    std::size_t referenced_column_bytes = 0;
    std::size_t copied_table_bytes = 0;
    std::size_t referenced_table_bytes = 0;
    std::size_t resource_bytes = 0;

    std::size_t copied_bytes() const noexcept { return copied_column_bytes + copied_table_bytes + resource_bytes; }
    std::size_t referenced_bytes() const noexcept { return referenced_column_bytes + referenced_table_bytes; }
    std::size_t slot_bytes() const noexcept { return copied_bytes() + referenced_bytes(); }
    double dirty_chunk_ratio() const noexcept {
        return chunks == 0 ? 0.0 : static_cast<double>(dirty_chunks) / static_cast<double>(chunks);
    }
};

struct SnapshotRestoreStats {
    std::uint64_t tick = 0;
    std::uint32_t evicted_slots = 0;
    std::uint32_t removed_archetypes = 0;
    std::uint32_t copied_columns = 0;
    std::uint32_t skipped_columns = 0;
    std::uint32_t copied_pages = 0;
    std::uint32_t skipped_pages = 0;
    std::size_t copied_bytes = 0;
};

class SnapshotRing {
public:
    SnapshotRing(std::uint32_t capacity, SnapshotMode mode);
    ~SnapshotRing();

    SnapshotRing(const SnapshotRing&) = delete;
    SnapshotRing& operator=(const SnapshotRing&) = delete;

    const SnapshotSlotStats& take(World& world, const Scheduler* scheduler = nullptr);
    std::optional<SnapshotRestoreStats> restore(World& world, Scheduler* scheduler, std::uint64_t tick);
    void clear() noexcept;

    std::uint32_t capacity() const noexcept { return capacity_; }
    std::uint32_t occupancy() const noexcept { return static_cast<std::uint32_t>(order_.size()); }
    SnapshotMode mode() const noexcept { return mode_; }
    bool holds(std::uint64_t tick) const noexcept;
    std::optional<std::uint64_t> oldest_tick() const noexcept;
    std::optional<std::uint64_t> newest_tick() const noexcept;
    const SnapshotSlotStats& slot_stats(std::uint32_t age) const noexcept;
    SnapshotPoolStats pool_stats() const noexcept { return pool_.stats(); }
    std::size_t storage_growths() const noexcept { return storage_growths_; }

private:
    struct BlockRef {
        std::uint32_t block = no_snapshot_block;
        std::uint64_t version = 0;
    };

    struct ArchetypeEntry {
        std::uint32_t first_chunk = 0;
        std::uint32_t chunk_count = 0;
        std::uint32_t first_column = 0;
        std::uint32_t column_count = 0;
        std::size_t entity_count = 0;
    };

    struct Slot {
        std::uint64_t tick = 0;
        std::uint64_t world_version = 0;
        std::uint64_t seed = 0;
        std::size_t component_count = 0;
        std::size_t resource_count = 0;
        std::size_t record_count = 0;
        std::uint32_t free_head = 0;
        std::size_t alive_count = 0;
        bool has_scheduler = false;
        std::vector<BlockRef> pages;
        std::vector<ArchetypeEntry> archetypes;
        std::vector<std::uint32_t> chunk_rows;
        std::vector<BlockRef> columns;
        std::vector<std::byte> resources;
        std::vector<std::uint64_t> run_versions;
        SnapshotSlotStats stats;

        std::size_t storage_capacity() const noexcept;
    };

    BlockRef capture_block(const std::byte* source, std::size_t bytes, std::uint64_t version,
                           const BlockRef* previous, std::uint64_t previous_world_version, bool& copied);
    void capture_entity_table(Slot& slot, const World& world, const Slot* previous);
    void capture_archetypes(Slot& slot, const World& world, const Slot* previous);
    void capture_resources(Slot& slot, const World& world);
    void restore_entity_table(const Slot& slot, World& world, SnapshotRestoreStats& stats);
    void restore_archetypes(const Slot& slot, World& world, SnapshotRestoreStats& stats);
    void restore_resources(const Slot& slot, World& world);
    bool can_skip(std::uint64_t current_version, const BlockRef& stored, std::uint64_t slot_world_version) const noexcept;
    void release_slot(Slot& slot) noexcept;
    void evict_newest() noexcept;
    void evict_oldest() noexcept;

    std::uint32_t capacity_;
    SnapshotMode mode_;
    const World* owner_ = nullptr;
    SnapshotBlockPool pool_;
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> order_;
    std::vector<std::uint32_t> free_slots_;
    std::size_t storage_growths_ = 0;
};

}
