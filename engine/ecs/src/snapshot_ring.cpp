#include "strata/ecs/snapshot_ring.h"

#include <cstring>
#include <span>

#include "strata/core/assertion.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/world.h"

namespace strata::ecs {

std::string_view snapshot_mode_name(SnapshotMode mode) noexcept {
    return mode == SnapshotMode::full ? "full" : "dirty";
}

std::optional<SnapshotMode> parse_snapshot_mode(std::string_view text) noexcept {
    if (text == "full") {
        return SnapshotMode::full;
    }
    if (text == "dirty") {
        return SnapshotMode::dirty;
    }
    return std::nullopt;
}

std::size_t SnapshotRing::Slot::storage_capacity() const noexcept {
    return pages.capacity() * sizeof(BlockRef) + archetypes.capacity() * sizeof(ArchetypeEntry) +
           chunk_rows.capacity() * sizeof(std::uint32_t) + columns.capacity() * sizeof(BlockRef) +
           resources.capacity() + run_versions.capacity() * sizeof(std::uint64_t);
}

SnapshotRing::SnapshotRing(std::uint32_t capacity, SnapshotMode mode) : capacity_(capacity), mode_(mode) {
    STRATA_ASSERT_MSG(capacity >= 1, "a snapshot ring holds at least one slot");
    slots_.resize(static_cast<std::size_t>(capacity) + 1);
    order_.reserve(slots_.size());
    free_slots_.reserve(slots_.size());
    for (std::size_t index = slots_.size(); index > 0; --index) {
        free_slots_.push_back(static_cast<std::uint32_t>(index - 1));
    }
}

SnapshotRing::~SnapshotRing() { clear(); }

bool SnapshotRing::holds(std::uint64_t tick) const noexcept {
    for (const std::uint32_t index : order_) {
        if (slots_[index].tick == tick) {
            return true;
        }
    }
    return false;
}

std::optional<std::uint64_t> SnapshotRing::oldest_tick() const noexcept {
    if (order_.empty()) {
        return std::nullopt;
    }
    return slots_[order_.front()].tick;
}

std::optional<std::uint64_t> SnapshotRing::newest_tick() const noexcept {
    if (order_.empty()) {
        return std::nullopt;
    }
    return slots_[order_.back()].tick;
}

const SnapshotSlotStats& SnapshotRing::slot_stats(std::uint32_t age) const noexcept {
    STRATA_ASSERT(age < order_.size());
    return slots_[order_[age]].stats;
}

void SnapshotRing::release_slot(Slot& slot) noexcept {
    for (const BlockRef& page : slot.pages) {
        if (page.block != no_snapshot_block) {
            pool_.release(page.block);
        }
    }
    for (const BlockRef& column : slot.columns) {
        if (column.block != no_snapshot_block) {
            pool_.release(column.block);
        }
    }
    slot.pages.clear();
    slot.columns.clear();
}

void SnapshotRing::evict_newest() noexcept {
    const std::uint32_t index = order_.back();
    release_slot(slots_[index]);
    order_.pop_back();
    free_slots_.push_back(index);
}

void SnapshotRing::evict_oldest() noexcept {
    const std::uint32_t index = order_.front();
    release_slot(slots_[index]);
    order_.erase(order_.begin());
    free_slots_.push_back(index);
}

void SnapshotRing::clear() noexcept {
    while (!order_.empty()) {
        evict_newest();
    }
}

SnapshotRing::BlockRef SnapshotRing::capture_block(const std::byte* source, std::size_t bytes, std::uint64_t version,
                                                   const BlockRef* previous, std::uint64_t previous_world_version,
                                                   bool& copied) {
    copied = false;
    if (bytes == 0) {
        return BlockRef{no_snapshot_block, version};
    }
    if (mode_ == SnapshotMode::dirty && previous != nullptr && previous->block != no_snapshot_block &&
        previous->version == version && version < previous_world_version) {
        STRATA_ASSERT_MSG(pool_.payload_bytes(previous->block) == bytes,
                          "an unchanged column version must describe an unchanged column");
        pool_.retain(previous->block);
        return *previous;
    }
    const std::uint32_t block = pool_.acquire(bytes);
    std::memcpy(pool_.data(block), source, bytes);
    copied = true;
    return BlockRef{block, version};
}

void SnapshotRing::capture_entity_table(Slot& slot, const World& world, const Slot* previous) {
    const EntityTable& table = world.entities_;
    slot.record_count = table.records().size();
    slot.free_head = table.free_head();
    slot.alive_count = table.alive_count();
    for (std::uint32_t page = 0; page < table.page_count(); ++page) {
        const std::span<const EntityRecord> records = table.page(page);
        const BlockRef* earlier =
            previous != nullptr && page < previous->pages.size() ? &previous->pages[page] : nullptr;
        bool copied = false;
        slot.pages.push_back(capture_block(reinterpret_cast<const std::byte*>(records.data()), records.size_bytes(),
                                           table.page_version(page), earlier,
                                           previous != nullptr ? previous->world_version : 0, copied));
        if (copied) {
            ++slot.stats.copied_pages;
            slot.stats.copied_table_bytes += records.size_bytes();
        } else {
            ++slot.stats.referenced_pages;
            slot.stats.referenced_table_bytes += records.size_bytes();
        }
    }
}

void SnapshotRing::capture_archetypes(Slot& slot, const World& world, const Slot* previous) {
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const Archetype& archetype = world.archetype(index);
        ArchetypeEntry entry;
        entry.first_chunk = static_cast<std::uint32_t>(slot.chunk_rows.size());
        entry.chunk_count = archetype.chunk_count();
        entry.first_column = static_cast<std::uint32_t>(slot.columns.size());
        entry.column_count = archetype.column_count();
        entry.entity_count = archetype.entity_count();
        const ArchetypeEntry* earlier =
            previous != nullptr && index < previous->archetypes.size() ? &previous->archetypes[index] : nullptr;
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const std::uint32_t rows = archetype.chunk_size(chunk);
            slot.chunk_rows.push_back(rows);
            const bool chunk_existed = earlier != nullptr && chunk < earlier->chunk_count;
            bool chunk_dirty = false;
            for (std::uint32_t column = 0; column < archetype.column_count(); ++column) {
                const std::size_t bytes = static_cast<std::size_t>(rows) * archetype.column_size(column);
                const BlockRef* earlier_column =
                    chunk_existed
                        ? &previous->columns[earlier->first_column + chunk * earlier->column_count + column]
                        : nullptr;
                bool copied = false;
                slot.columns.push_back(capture_block(archetype.column_data(chunk, column), bytes,
                                                     archetype.column_version(chunk, column), earlier_column,
                                                     previous != nullptr ? previous->world_version : 0, copied));
                if (bytes == 0) {
                    continue;
                }
                if (copied) {
                    chunk_dirty = true;
                    ++slot.stats.copied_columns;
                    slot.stats.copied_column_bytes += bytes;
                } else {
                    ++slot.stats.referenced_columns;
                    slot.stats.referenced_column_bytes += bytes;
                }
            }
            if (chunk_dirty) {
                ++slot.stats.dirty_chunks;
            }
        }
        slot.stats.chunks += archetype.chunk_count();
        slot.archetypes.push_back(entry);
    }
    slot.stats.archetypes = static_cast<std::uint32_t>(slot.archetypes.size());
}

void SnapshotRing::capture_resources(Slot& slot, const World& world) {
    const ResourceStore& resources = world.resources();
    slot.resource_count = resources.count();
    for (ResourceId id = 0; id < resources.count(); ++id) {
        STRATA_ASSERT_MSG(resources.contains(id), "every registered resource holds a value");
        const std::size_t size = resources.registry().info(id).size;
        const std::byte* bytes = resources.bytes(id);
        slot.resources.insert(slot.resources.end(), bytes, bytes + size);
    }
    slot.stats.resource_bytes = slot.resources.size();
}

const SnapshotSlotStats& SnapshotRing::take(World& world, const Scheduler* scheduler) {
    STRATA_ASSERT_MSG(owner_ == nullptr || owner_ == &world, "a snapshot ring serves exactly one world");
    owner_ = &world;
    while (!order_.empty() && slots_[order_.back()].tick >= world.tick()) {
        evict_newest();
    }
    STRATA_ASSERT(!free_slots_.empty());
    const std::uint32_t index = free_slots_.back();
    free_slots_.pop_back();
    Slot& slot = slots_[index];
    const Slot* previous = order_.empty() ? nullptr : &slots_[order_.back()];
    const std::size_t capacity_before = slot.storage_capacity();

    slot.pages.clear();
    slot.archetypes.clear();
    slot.chunk_rows.clear();
    slot.columns.clear();
    slot.resources.clear();
    slot.run_versions.clear();
    slot.stats = SnapshotSlotStats{};
    slot.tick = world.tick();
    slot.seed = world.seed();
    slot.world_version = world.begin_change_epoch();
    slot.component_count = world.components().count();
    slot.has_scheduler = scheduler != nullptr;
    if (scheduler != nullptr) {
        scheduler->copy_run_versions(slot.run_versions);
    }
    capture_entity_table(slot, world, previous);
    capture_archetypes(slot, world, previous);
    capture_resources(slot, world);
    slot.stats.tick = slot.tick;

    if (slot.storage_capacity() > capacity_before) {
        ++storage_growths_;
    }
    order_.push_back(index);
    if (order_.size() > capacity_) {
        evict_oldest();
    }
    return slot.stats;
}

bool SnapshotRing::can_skip(std::uint64_t current_version, const BlockRef& stored,
                            std::uint64_t slot_world_version) const noexcept {
    return mode_ == SnapshotMode::dirty && current_version == stored.version && stored.version < slot_world_version;
}

void SnapshotRing::restore_entity_table(const Slot& slot, World& world, SnapshotRestoreStats& stats) {
    EntityTable& table = world.entities_;
    const std::uint32_t pages_before = table.page_count();
    table.restore_shape(slot.record_count, slot.free_head, slot.alive_count);
    STRATA_ASSERT(table.page_count() == slot.pages.size());
    for (std::uint32_t page = 0; page < slot.pages.size(); ++page) {
        const BlockRef& stored = slot.pages[page];
        if (page < pages_before && can_skip(table.page_version(page), stored, slot.world_version)) {
            ++stats.skipped_pages;
            continue;
        }
        const std::span<EntityRecord> records = table.page_for_restore(page, stored.version);
        STRATA_ASSERT(stored.block != no_snapshot_block && pool_.payload_bytes(stored.block) == records.size_bytes());
        std::memcpy(records.data(), pool_.data(stored.block), records.size_bytes());
        ++stats.copied_pages;
        stats.copied_bytes += records.size_bytes();
    }
}

void SnapshotRing::restore_archetypes(const Slot& slot, World& world, SnapshotRestoreStats& stats) {
    STRATA_ASSERT_MSG(world.archetype_count() >= slot.archetypes.size(),
                      "every archetype of a held snapshot still exists in the world");
    stats.removed_archetypes = static_cast<std::uint32_t>(world.archetype_count() - slot.archetypes.size());
    world.truncate_archetypes(slot.archetypes.size());
    for (std::size_t index = 0; index < slot.archetypes.size(); ++index) {
        const ArchetypeEntry& entry = slot.archetypes[index];
        Archetype& archetype = *world.archetypes_[index];
        STRATA_ASSERT(archetype.column_count() == entry.column_count);
        const std::uint32_t chunks_before = archetype.chunk_count();
        archetype.restore_chunk_count(entry.chunk_count, world.allocator_);
        archetype.entity_count_ = entry.entity_count;
        for (std::uint32_t chunk = 0; chunk < entry.chunk_count; ++chunk) {
            const std::uint32_t rows = slot.chunk_rows[entry.first_chunk + chunk];
            archetype.chunks_[chunk].count = rows;
            for (std::uint32_t column = 0; column < entry.column_count; ++column) {
                const BlockRef& stored = slot.columns[entry.first_column + chunk * entry.column_count + column];
                const std::size_t bytes = static_cast<std::size_t>(rows) * archetype.column_size(column);
                if (chunk < chunks_before &&
                    can_skip(archetype.column_version(chunk, column), stored, slot.world_version)) {
                    if (bytes > 0) {
                        ++stats.skipped_columns;
                    }
                    continue;
                }
                if (bytes > 0) {
                    STRATA_ASSERT(stored.block != no_snapshot_block && pool_.payload_bytes(stored.block) == bytes);
                    std::memcpy(archetype.chunks_[chunk].data + archetype.column_offsets_[column],
                                pool_.data(stored.block), bytes);
                    ++stats.copied_columns;
                    stats.copied_bytes += bytes;
                }
                archetype.mark_column_written(chunk, column, stored.version);
            }
        }
    }
}

void SnapshotRing::restore_resources(const Slot& slot, World& world) {
    ResourceStore& resources = world.resources_;
    STRATA_ASSERT_MSG(resources.count() == slot.resource_count, "resources were inserted after the snapshot");
    std::size_t offset = 0;
    for (ResourceId id = 0; id < resources.count(); ++id) {
        const std::size_t size = resources.registry().info(id).size;
        std::memcpy(resources.bytes_mut(id), slot.resources.data() + offset, size);
        offset += size;
    }
}

std::optional<SnapshotRestoreStats> SnapshotRing::restore(World& world, Scheduler* scheduler, std::uint64_t tick) {
    if (!holds(tick)) {
        return std::nullopt;
    }
    STRATA_ASSERT_MSG(owner_ == &world, "a snapshot ring restores only the world it captured");
    SnapshotRestoreStats stats;
    stats.tick = tick;
    while (slots_[order_.back()].tick != tick) {
        evict_newest();
        ++stats.evicted_slots;
    }
    const Slot& slot = slots_[order_.back()];
    STRATA_ASSERT_MSG(world.seed() == slot.seed, "a snapshot restores into a world with the same seed");
    STRATA_ASSERT_MSG(world.components().count() == slot.component_count,
                      "components were registered after the snapshot");
    restore_resources(slot, world);
    restore_entity_table(slot, world, stats);
    restore_archetypes(slot, world, stats);
    if (scheduler != nullptr) {
        STRATA_ASSERT_MSG(slot.has_scheduler, "the snapshot was taken without the scheduler");
        scheduler->restore_run_versions(slot.run_versions);
    }
    world.tick_ = slot.tick;
    world.change_version_ = slot.world_version;
    return stats;
}

}
