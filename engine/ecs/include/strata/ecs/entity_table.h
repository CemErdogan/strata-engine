#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "strata/ecs/entity.h"

namespace strata::ecs {

inline constexpr std::uint32_t dead_archetype = 0xffffffffU;
inline constexpr std::uint32_t no_free_index = 0xffffffffU;

struct EntityRecord {
    std::uint32_t generation = 0;
    std::uint32_t archetype = dead_archetype;
    std::uint32_t chunk = 0;
    std::uint32_t row = no_free_index;
};

inline constexpr std::uint32_t entity_records_per_page = 1024;
inline constexpr std::size_t entity_page_bytes = entity_records_per_page * sizeof(EntityRecord);

class EntityTable {
public:
    Entity allocate(std::uint64_t version);
    void release(Entity entity, std::uint64_t version) noexcept;

    bool alive(Entity entity) const noexcept {
        return entity.index < records_.size() && records_[entity.index].generation == entity.generation &&
               records_[entity.index].archetype != dead_archetype;
    }

    EntityRecord& record_for_write(std::uint32_t index, std::uint64_t version) noexcept {
        page_versions_[index / entity_records_per_page] = version;
        return records_[index];
    }
    const EntityRecord& record(std::uint32_t index) const noexcept { return records_[index]; }

    std::span<const EntityRecord> records() const noexcept { return records_; }
    std::uint32_t free_head() const noexcept { return free_head_; }
    std::size_t alive_count() const noexcept { return alive_count_; }

    std::uint32_t page_count() const noexcept { return static_cast<std::uint32_t>(page_versions_.size()); }
    std::uint64_t page_version(std::uint32_t page) const noexcept { return page_versions_[page]; }
    std::uint32_t page_record_count(std::uint32_t page) const noexcept;
    std::span<const EntityRecord> page(std::uint32_t page) const noexcept;

    void restore_shape(std::size_t record_count, std::uint32_t free_head, std::size_t alive_count);
    std::span<EntityRecord> page_for_restore(std::uint32_t page, std::uint64_t version) noexcept;

private:
    std::vector<EntityRecord> records_;
    std::vector<std::uint64_t> page_versions_;
    std::uint32_t free_head_ = no_free_index;
    std::size_t alive_count_ = 0;
};

}
