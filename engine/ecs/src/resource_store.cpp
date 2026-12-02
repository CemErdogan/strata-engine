#include "strata/ecs/resource_store.h"

#include "strata/core/assertion.h"

namespace strata::ecs {

std::byte* ResourceStore::storage_for(ResourceId id) {
    if (blocks_.size() <= id) {
        blocks_.resize(static_cast<std::size_t>(id) + 1);
    }
    if (!blocks_[id].valid()) {
        const TypeInfo& info = registry_.info(id);
        blocks_[id] = core::AlignedBlock(info.size, info.alignment);
        STRATA_ASSERT_MSG(blocks_[id].valid(), "resource allocation failed");
    }
    return blocks_[id].data();
}

}
