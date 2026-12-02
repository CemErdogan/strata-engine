#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "strata/core/chunk_allocator.h"
#include "strata/core/hash_map.h"
#include "strata/core/pcg32.h"
#include "strata/ecs/archetype.h"
#include "strata/ecs/archetype_stats.h"
#include "strata/ecs/command_buffer.h"
#include "strata/ecs/component.h"
#include "strata/ecs/component_value.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/entity_table.h"
#include "strata/ecs/resource_store.h"
#include "strata/ecs/type_mask.h"
#include "strata/ecs/type_registry.h"

namespace strata::ecs {

inline constexpr std::uint64_t initial_change_version = 1;

enum class CommandMergeRule : std::uint8_t { allow_shared_keys, one_buffer_per_key };

class SnapshotRing;

class World {
public:
    explicit World(std::uint64_t seed = 0);

    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) = delete;
    World& operator=(World&&) = delete;

    template <Component T>
    ComponentId register_component() {
        return components_.register_type<T>();
    }

    template <Component T>
    ComponentId component_id() const noexcept {
        return components_.require<T>();
    }

    const TypeRegistry& components() const noexcept { return components_; }

    Entity create();
    Entity create_from(std::span<const ComponentValue> values);

    template <Component... Ts>
    Entity create_with(const Ts&... values) {
        const std::array<ComponentValue, sizeof...(Ts)> list = {ComponentValue{components_.require<Ts>(), &values}...};
        return create_from(list);
    }

    bool destroy(Entity entity);
    bool alive(Entity entity) const noexcept { return entities_.alive(entity); }
    std::size_t entity_count() const noexcept { return entities_.alive_count(); }

    bool add_bytes(Entity entity, ComponentId id, const void* bytes);
    bool remove_id(Entity entity, ComponentId id);
    bool has_id(Entity entity, ComponentId id) const noexcept;
    const void* get_bytes(Entity entity, ComponentId id) const noexcept;
    void* get_bytes_mut(Entity entity, ComponentId id) noexcept;

    template <Component T>
    bool add(Entity entity, const T& value = T{}) {
        return add_bytes(entity, components_.require<T>(), &value);
    }

    template <Component T>
    bool remove(Entity entity) {
        return remove_id(entity, components_.require<T>());
    }

    template <Component T>
    bool has(Entity entity) const noexcept {
        const ComponentId id = components_.find<T>();
        return id != invalid_type_id && has_id(entity, id);
    }

    template <DataComponent T>
    const T* get(Entity entity) const noexcept {
        const ComponentId id = components_.find<T>();
        return id == invalid_type_id ? nullptr : static_cast<const T*>(get_bytes(entity, id));
    }

    template <DataComponent T>
    T* get_mut(Entity entity) noexcept {
        const ComponentId id = components_.find<T>();
        return id == invalid_type_id ? nullptr : static_cast<T*>(get_bytes_mut(entity, id));
    }

    template <DataComponent T>
    bool set(Entity entity, const T& value) {
        T* target = get_mut<T>(entity);
        if (target == nullptr) {
            return false;
        }
        *target = value;
        return true;
    }

    template <DataComponent T>
    ResourceId insert_resource(const T& value) {
        return resources_.insert(value);
    }

    template <DataComponent T>
    const T* resource() const noexcept {
        return resources_.find<T>();
    }

    template <DataComponent T>
    T* resource_mut() noexcept {
        return resources_.find_mut<T>();
    }

    template <DataComponent T>
    ResourceId resource_id() const noexcept {
        const ResourceId id = resources_.id_of<T>();
        STRATA_ASSERT_MSG(id != invalid_type_id, "resource used before insertion");
        return id;
    }

    const ResourceStore& resources() const noexcept { return resources_; }

    std::size_t archetype_count() const noexcept { return archetypes_.size(); }
    std::uint64_t archetype_epoch() const noexcept { return archetype_epoch_; }
    const Archetype& archetype(std::size_t index) const noexcept { return *archetypes_[index]; }
    Archetype& archetype_for_iteration(std::size_t index) noexcept { return *archetypes_[index]; }
    ArchetypeStats archetype_stats(std::size_t index) const noexcept;
    std::vector<ArchetypeStats> all_archetype_stats() const;
    const EntityTable& entity_table() const noexcept { return entities_; }
    const core::ChunkAllocator& chunk_allocator() const noexcept { return allocator_; }

    std::uint64_t tick() const noexcept { return tick_; }
    void advance_tick() noexcept { ++tick_; }
    std::uint64_t change_version() const noexcept { return change_version_; }
    std::uint64_t begin_change_epoch() noexcept { return ++change_version_; }
    std::uint64_t reserve_change_versions(std::uint64_t count) noexcept { return change_version_ += count; }

    std::uint64_t seed() const noexcept { return seed_; }
    core::Pcg32 random_stream(std::uint32_t system_id, std::uint64_t subject) const noexcept;
    core::Pcg32 random_stream(std::uint32_t system_id, Entity entity) const noexcept {
        return random_stream(system_id, entity.packed());
    }

    CommandBuffer make_command_buffer(std::uint32_t buffer_id = 0) const noexcept {
        return CommandBuffer(components_, buffer_id);
    }
    void apply_commands(CommandBuffer& buffer);
    void apply_commands(std::span<CommandBuffer* const> buffers,
                        CommandMergeRule rule = CommandMergeRule::allow_shared_keys);

    std::uint64_t state_hash() const noexcept;

private:
    friend class SnapshotRing;

    void truncate_archetypes(std::size_t count);
    std::uint32_t find_or_create_archetype(const TypeMask& mask);
    std::uint32_t archetype_with(std::uint32_t source, ComponentId id);
    std::uint32_t archetype_without(std::uint32_t source, ComponentId id);
    RowLocation place_entity(Entity entity, std::uint32_t archetype);
    void remove_from_archetype(const EntityRecord& record);
    void move_entity(Entity entity, std::uint32_t target_archetype);

    std::uint64_t seed_;
    std::uint64_t tick_ = 0;
    std::uint64_t change_version_ = initial_change_version;
    std::uint64_t archetype_epoch_ = 0;
    TypeRegistry components_;
    ResourceStore resources_;
    EntityTable entities_;
    core::ChunkAllocator allocator_;
    std::vector<std::unique_ptr<Archetype>> archetypes_;
    core::HashMap<TypeMask, std::uint32_t, TypeMaskHash> archetype_by_mask_;
};

}
