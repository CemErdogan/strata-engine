#include "strata/ecs/world.h"

#include <algorithm>
#include <cstring>

#include "strata/core/assertion.h"
#include "strata/core/integer_mix.h"

namespace strata::ecs {

World::World(std::uint64_t seed) : seed_(seed) {
    find_or_create_archetype(TypeMask{});
}

std::uint32_t World::find_or_create_archetype(const TypeMask& mask) {
    if (const std::uint32_t* existing = archetype_by_mask_.find(mask)) {
        return *existing;
    }
    std::vector<ComponentId> sorted_ids;
    for (ComponentId id = 0; id < max_type_ids; ++id) {
        if (mask.test(id)) {
            sorted_ids.push_back(id);
        }
    }
    const std::uint32_t index = static_cast<std::uint32_t>(archetypes_.size());
    archetypes_.push_back(std::make_unique<Archetype>(index, sorted_ids, components_));
    archetype_by_mask_.insert(mask, index);
    return index;
}

void World::truncate_archetypes(std::size_t count) {
    STRATA_ASSERT(count >= 1 && count <= archetypes_.size());
    if (count == archetypes_.size()) {
        return;
    }
    while (archetypes_.size() > count) {
        Archetype& doomed = *archetypes_.back();
        doomed.release_all_chunks(allocator_);
        archetype_by_mask_.erase(doomed.mask());
        archetypes_.pop_back();
    }
    const auto prune = [count](core::HashMap<ComponentId, std::uint32_t>& edges) {
        bool erased = true;
        while (erased) {
            erased = false;
            for (const auto& entry : edges.entries()) {
                if (entry.value >= count) {
                    const ComponentId key = entry.key;
                    edges.erase(key);
                    erased = true;
                    break;
                }
            }
        }
    };
    for (const auto& archetype : archetypes_) {
        prune(archetype->add_edges_);
        prune(archetype->remove_edges_);
    }
    ++archetype_epoch_;
}

std::uint32_t World::archetype_with(std::uint32_t source, ComponentId id) {
    if (const std::uint32_t* edge = archetypes_[source]->add_edges_.find(id)) {
        return *edge;
    }
    TypeMask mask = archetypes_[source]->mask();
    mask.set(id);
    const std::uint32_t target = find_or_create_archetype(mask);
    archetypes_[source]->add_edges_.insert(id, target);
    return target;
}

std::uint32_t World::archetype_without(std::uint32_t source, ComponentId id) {
    if (const std::uint32_t* edge = archetypes_[source]->remove_edges_.find(id)) {
        return *edge;
    }
    TypeMask mask = archetypes_[source]->mask();
    mask.reset(id);
    const std::uint32_t target = find_or_create_archetype(mask);
    archetypes_[source]->remove_edges_.insert(id, target);
    return target;
}

RowLocation World::place_entity(Entity entity, std::uint32_t archetype) {
    const RowLocation location = archetypes_[archetype]->append_row(entity, allocator_, change_version_);
    EntityRecord& record = entities_.record_for_write(entity.index, change_version_);
    record.archetype = archetype;
    record.chunk = location.chunk;
    record.row = location.row;
    return location;
}

void World::remove_from_archetype(const EntityRecord& record) {
    const Entity moved = archetypes_[record.archetype]->remove_row(RowLocation{record.chunk, record.row}, allocator_,
                                                                   change_version_);
    if (!moved.is_null()) {
        EntityRecord& moved_record = entities_.record_for_write(moved.index, change_version_);
        moved_record.chunk = record.chunk;
        moved_record.row = record.row;
    }
}

void World::move_entity(Entity entity, std::uint32_t target_archetype) {
    const EntityRecord before = entities_.record(entity.index);
    Archetype& source = *archetypes_[before.archetype];
    Archetype& target = *archetypes_[target_archetype];
    const RowLocation destination = target.append_row(entity, allocator_, change_version_);
    const RowLocation origin{before.chunk, before.row};
    for (std::uint32_t column = 1; column < target.column_count(); ++column) {
        const std::uint32_t size = target.column_size(column);
        const std::uint32_t source_column = source.column_of(target.component_ids()[column - 1]);
        if (size > 0 && source_column != no_column) {
            std::memcpy(target.element(destination, column), source.element(origin, source_column), size);
        }
    }
    remove_from_archetype(before);
    EntityRecord& record = entities_.record_for_write(entity.index, change_version_);
    record.archetype = target_archetype;
    record.chunk = destination.chunk;
    record.row = destination.row;
}

Entity World::create() {
    const Entity entity = entities_.allocate(change_version_);
    place_entity(entity, 0);
    return entity;
}

Entity World::create_from(std::span<const ComponentValue> values) {
    TypeMask mask;
    for (const ComponentValue& value : values) {
        STRATA_ASSERT(value.id < components_.count());
        mask.set(value.id);
    }
    const std::uint32_t archetype_index = find_or_create_archetype(mask);
    const Entity entity = entities_.allocate(change_version_);
    const RowLocation location = place_entity(entity, archetype_index);
    Archetype& archetype = *archetypes_[archetype_index];
    for (const ComponentValue& value : values) {
        const std::uint32_t column = archetype.column_of(value.id);
        const std::uint32_t size = archetype.column_size(column);
        if (size > 0) {
            std::memcpy(archetype.element(location, column), value.bytes, size);
        }
    }
    return entity;
}

bool World::destroy(Entity entity) {
    if (!entities_.alive(entity)) {
        return false;
    }
    const EntityRecord record = entities_.record(entity.index);
    remove_from_archetype(record);
    entities_.release(entity, change_version_);
    return true;
}

bool World::has_id(Entity entity, ComponentId id) const noexcept {
    return entities_.alive(entity) && archetypes_[entities_.record(entity.index).archetype]->mask().test(id);
}

const void* World::get_bytes(Entity entity, ComponentId id) const noexcept {
    if (!entities_.alive(entity)) {
        return nullptr;
    }
    const EntityRecord& record = entities_.record(entity.index);
    const Archetype& archetype = *archetypes_[record.archetype];
    const std::uint32_t column = archetype.column_of(id);
    if (column == no_column || archetype.column_size(column) == 0) {
        return nullptr;
    }
    return archetype.element(RowLocation{record.chunk, record.row}, column);
}

void* World::get_bytes_mut(Entity entity, ComponentId id) noexcept {
    if (!entities_.alive(entity)) {
        return nullptr;
    }
    const EntityRecord& record = entities_.record(entity.index);
    Archetype& archetype = *archetypes_[record.archetype];
    const std::uint32_t column = archetype.column_of(id);
    if (column == no_column || archetype.column_size(column) == 0) {
        return nullptr;
    }
    archetype.mark_column_written(record.chunk, column, change_version_);
    return archetype.element(RowLocation{record.chunk, record.row}, column);
}

bool World::add_bytes(Entity entity, ComponentId id, const void* bytes) {
    if (!entities_.alive(entity)) {
        return false;
    }
    STRATA_ASSERT(id < components_.count());
    const std::uint32_t source = entities_.record(entity.index).archetype;
    if (!archetypes_[source]->mask().test(id)) {
        move_entity(entity, archetype_with(source, id));
    }
    const EntityRecord& record = entities_.record(entity.index);
    Archetype& archetype = *archetypes_[record.archetype];
    const std::uint32_t column = archetype.column_of(id);
    archetype.mark_column_written(record.chunk, column, change_version_);
    const std::uint32_t size = archetype.column_size(column);
    if (size > 0) {
        std::memcpy(archetype.element(RowLocation{record.chunk, record.row}, column), bytes, size);
    }
    return true;
}

bool World::remove_id(Entity entity, ComponentId id) {
    if (!entities_.alive(entity)) {
        return false;
    }
    const std::uint32_t source = entities_.record(entity.index).archetype;
    if (!archetypes_[source]->mask().test(id)) {
        return false;
    }
    move_entity(entity, archetype_without(source, id));
    return true;
}

ArchetypeStats World::archetype_stats(std::size_t index) const noexcept {
    const Archetype& archetype = *archetypes_[index];
    ArchetypeStats stats;
    stats.index = archetype.index();
    stats.component_ids = archetype.component_ids();
    stats.entity_count = archetype.entity_count();
    stats.chunk_count = archetype.chunk_count();
    stats.chunk_capacity = archetype.chunk_capacity();
    stats.bytes_per_entity = archetype.row_bytes();
    const std::size_t slots = static_cast<std::size_t>(stats.chunk_count) * stats.chunk_capacity;
    stats.fill_ratio = slots == 0 ? 0.0 : static_cast<double>(stats.entity_count) / static_cast<double>(slots);
    return stats;
}

std::vector<ArchetypeStats> World::all_archetype_stats() const {
    std::vector<ArchetypeStats> all;
    all.reserve(archetypes_.size());
    for (std::size_t index = 0; index < archetypes_.size(); ++index) {
        all.push_back(archetype_stats(index));
    }
    return all;
}

core::Pcg32 World::random_stream(std::uint32_t system_id, std::uint64_t subject) const noexcept {
    const std::uint64_t tick_key = core::combine64(core::combine64(seed_, tick_), subject >> 32U);
    return core::Pcg32::for_entity(tick_key, system_id, static_cast<std::uint32_t>(subject));
}

void World::apply_commands(CommandBuffer& buffer) {
    CommandBuffer* const list[] = {&buffer};
    apply_commands(std::span<CommandBuffer* const>(list));
}

void World::apply_commands(std::span<CommandBuffer* const> buffers, CommandMergeRule rule) {
    struct OrderedCommand {
        CommandKey key;
        std::uint32_t buffer;
        std::uint32_t record;
    };
    std::vector<OrderedCommand> order;
    std::vector<std::vector<Entity>> created(buffers.size());
    for (std::uint32_t buffer = 0; buffer < buffers.size(); ++buffer) {
        STRATA_ASSERT_MSG(&buffers[buffer]->components() == &components_, "command buffer belongs to another world");
        const auto records = buffers[buffer]->records();
        for (std::uint32_t record = 0; record < records.size(); ++record) {
            order.push_back(OrderedCommand{records[record].key, buffer, record});
        }
        created[buffer].assign(buffers[buffer]->pending_count(), null_entity);
    }
    std::sort(order.begin(), order.end(), [](const OrderedCommand& left, const OrderedCommand& right) {
        if (left.key != right.key) {
            return left.key < right.key;
        }
        if (left.buffer != right.buffer) {
            return left.buffer < right.buffer;
        }
        return left.record < right.record;
    });
    if (rule == CommandMergeRule::one_buffer_per_key) {
        for (std::size_t position = 1; position < order.size(); ++position) {
            STRATA_ASSERT_MSG(order[position].key != order[position - 1].key ||
                                  order[position].buffer == order[position - 1].buffer,
                              "one command key was recorded into two buffers; record keyed commands only from "
                              "chunk iteration and unkeyed commands only from the system body");
        }
    }

    const auto resolve = [&](std::uint32_t buffer, const CommandRecord& record) {
        if (record.pending == no_pending_entity) {
            return record.entity;
        }
        const Entity entity = created[buffer][record.pending];
        STRATA_ASSERT_MSG(!entity.is_null(), "command targets an entity created later in canonical order");
        return entity;
    };

    std::vector<ComponentValue> values;
    for (std::size_t position = 0; position < order.size(); ++position) {
        const OrderedCommand& entry = order[position];
        const CommandBuffer& buffer = *buffers[entry.buffer];
        const CommandRecord& record = buffer.records()[entry.record];
        switch (record.kind) {
        case CommandKind::create: {
            values.clear();
            while (position + 1 < order.size()) {
                const OrderedCommand& next = order[position + 1];
                if (next.buffer != entry.buffer || next.key != entry.key) {
                    break;
                }
                const CommandRecord& follower = buffer.records()[next.record];
                if (follower.kind != CommandKind::add || follower.pending != record.pending) {
                    break;
                }
                const auto duplicate = std::find_if(values.begin(), values.end(), [&](const ComponentValue& value) {
                    return value.id == follower.component;
                });
                const ComponentValue value{follower.component, buffer.payload(follower).data()};
                if (duplicate != values.end()) {
                    *duplicate = value;
                } else {
                    values.push_back(value);
                }
                ++position;
            }
            created[entry.buffer][record.pending] = create_from(values);
            break;
        }
        case CommandKind::destroy:
            destroy(record.entity);
            break;
        case CommandKind::add:
            add_bytes(resolve(entry.buffer, record), record.component, buffer.payload(record).data());
            break;
        case CommandKind::remove:
            remove_id(resolve(entry.buffer, record), record.component);
            break;
        }
    }
}

}
