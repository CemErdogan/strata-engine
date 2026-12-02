#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "strata/core/aligned_block.h"
#include "strata/ecs/component.h"
#include "strata/ecs/type_registry.h"

namespace strata::ecs {

class ResourceStore {
public:
    template <DataComponent T>
    ResourceId insert(const T& value) {
        const ResourceId id = registry_.register_type<T>();
        std::byte* storage = storage_for(id);
        std::memcpy(storage, &value, sizeof(T));
        return id;
    }

    template <DataComponent T>
    ResourceId id_of() const noexcept {
        return registry_.find<T>();
    }

    template <DataComponent T>
    const T* find() const noexcept {
        const ResourceId id = registry_.find<T>();
        return contains(id) ? reinterpret_cast<const T*>(blocks_[id].data()) : nullptr;
    }

    template <DataComponent T>
    T* find_mut() noexcept {
        const ResourceId id = registry_.find<T>();
        return contains(id) ? reinterpret_cast<T*>(blocks_[id].data()) : nullptr;
    }

    bool contains(ResourceId id) const noexcept { return id < blocks_.size() && blocks_[id].valid(); }
    const std::byte* bytes(ResourceId id) const noexcept { return blocks_[id].data(); }
    std::byte* bytes_mut(ResourceId id) noexcept { return blocks_[id].data(); }
    const TypeRegistry& registry() const noexcept { return registry_; }
    std::size_t count() const noexcept { return registry_.count(); }

private:
    std::byte* storage_for(ResourceId id);

    TypeRegistry registry_;
    std::vector<core::AlignedBlock> blocks_;
};

}
