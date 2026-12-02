#include "strata/ecs/entity_table.h"

#include <algorithm>

#include "strata/core/assertion.h"

namespace strata::ecs {
namespace {

std::size_t pages_for(std::size_t record_count) noexcept {
    return (record_count + entity_records_per_page - 1) / entity_records_per_page;
}

}

Entity EntityTable::allocate(std::uint64_t version) {
    std::uint32_t index = free_head_;
    if (index == no_free_index) {
        STRATA_ASSERT_MSG(records_.size() < invalid_entity_index, "entity index space exhausted");
        index = static_cast<std::uint32_t>(records_.size());
        records_.push_back(EntityRecord{});
        if (page_versions_.size() < pages_for(records_.size())) {
            page_versions_.push_back(version);
        }
    } else {
        free_head_ = records_[index].row;
    }
    EntityRecord& record = record_for_write(index, version);
    record.archetype = 0;
    record.chunk = 0;
    record.row = 0;
    ++alive_count_;
    return Entity{index, record.generation};
}

void EntityTable::release(Entity entity, std::uint64_t version) noexcept {
    STRATA_ASSERT(alive(entity));
    EntityRecord& record = record_for_write(entity.index, version);
    ++record.generation;
    record.archetype = dead_archetype;
    record.chunk = 0;
    record.row = free_head_;
    free_head_ = entity.index;
    --alive_count_;
}

std::uint32_t EntityTable::page_record_count(std::uint32_t page) const noexcept {
    const std::size_t first = static_cast<std::size_t>(page) * entity_records_per_page;
    return static_cast<std::uint32_t>(std::min<std::size_t>(entity_records_per_page, records_.size() - first));
}

std::span<const EntityRecord> EntityTable::page(std::uint32_t page) const noexcept {
    const std::size_t first = static_cast<std::size_t>(page) * entity_records_per_page;
    return std::span<const EntityRecord>(records_).subspan(first, page_record_count(page));
}

void EntityTable::restore_shape(std::size_t record_count, std::uint32_t free_head, std::size_t alive_count) {
    records_.resize(record_count);
    page_versions_.resize(pages_for(record_count), 0);
    free_head_ = free_head;
    alive_count_ = alive_count;
}

std::span<EntityRecord> EntityTable::page_for_restore(std::uint32_t page, std::uint64_t version) noexcept {
    page_versions_[page] = version;
    const std::size_t first = static_cast<std::size_t>(page) * entity_records_per_page;
    return std::span<EntityRecord>(records_).subspan(first, page_record_count(page));
}

}
