#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "strata/core/hash_map.h"
#include "strata/ecs/component.h"

namespace strata::ecs {

class TypeRegistry {
public:
    template <Component T>
    std::uint32_t register_type() {
        return register_info(type_info_of<T>());
    }

    template <Component T>
    std::uint32_t find() const noexcept {
        return find_key(type_key_of<T>());
    }

    template <Component T>
    std::uint32_t require() const noexcept {
        const std::uint32_t id = find<T>();
        STRATA_ASSERT_MSG(id != invalid_type_id, "type used before registration");
        return id;
    }

    std::uint32_t register_info(const TypeInfo& info);
    std::uint32_t find_key(const TypeKey& key) const noexcept;

    const TypeInfo& info(std::uint32_t id) const noexcept;
    std::size_t count() const noexcept { return infos_.size(); }
    std::span<const TypeInfo> infos() const noexcept { return infos_; }

private:
    std::vector<TypeInfo> infos_;
    core::HashMap<std::uint64_t, std::uint32_t> ids_by_key_;
};

}
