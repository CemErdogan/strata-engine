#include "strata/ecs/type_registry.h"

#include "strata/core/assertion.h"

namespace strata::ecs {

std::uint32_t TypeRegistry::register_info(const TypeInfo& info) {
    if (const std::uint32_t* existing = ids_by_key_.find(info.key.hash)) {
        STRATA_ASSERT_MSG(infos_[*existing].key.name == info.key.name, "two types share one type key hash");
        STRATA_ASSERT_MSG(infos_[*existing].size == info.size && infos_[*existing].alignment == info.alignment,
                          "two different types share one qualified name");
        return *existing;
    }
    STRATA_ASSERT_MSG(infos_.size() < max_type_ids, "too many registered types");
    const std::uint32_t id = static_cast<std::uint32_t>(infos_.size());
    infos_.push_back(info);
    ids_by_key_.insert(info.key.hash, id);
    return id;
}

std::uint32_t TypeRegistry::find_key(const TypeKey& key) const noexcept {
    const std::uint32_t* existing = ids_by_key_.find(key.hash);
    if (existing == nullptr || infos_[*existing].key.name != key.name) {
        return invalid_type_id;
    }
    return *existing;
}

const TypeInfo& TypeRegistry::info(std::uint32_t id) const noexcept {
    STRATA_ASSERT(id < infos_.size());
    return infos_[id];
}

}
