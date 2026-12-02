#include "strata/core/hash64.h"
#include "strata/ecs/world.h"

namespace strata::ecs {
namespace {

void hash_entity_table(core::Hash64Stream& stream, const EntityTable& table) {
    const auto records = table.records();
    stream.update_value(static_cast<std::uint64_t>(records.size()));
    stream.update(records.data(), records.size_bytes());
    stream.update_value(table.free_head());
    stream.update_value(static_cast<std::uint64_t>(table.alive_count()));
}

void hash_archetype(core::Hash64Stream& stream, const Archetype& archetype) {
    stream.update_value(archetype.index());
    const auto ids = archetype.component_ids();
    stream.update_value(static_cast<std::uint32_t>(ids.size()));
    stream.update(ids.data(), ids.size_bytes());
    stream.update_value(static_cast<std::uint64_t>(archetype.entity_count()));
    stream.update_value(archetype.chunk_count());
    for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
        const std::uint32_t rows = archetype.chunk_size(chunk);
        stream.update_value(rows);
        for (std::uint32_t column = 0; column < archetype.column_count(); ++column) {
            const std::size_t bytes = static_cast<std::size_t>(rows) * archetype.column_size(column);
            if (bytes > 0) {
                stream.update(archetype.column_data(chunk, column), bytes);
            }
        }
    }
}

void hash_resources(core::Hash64Stream& stream, const ResourceStore& resources) {
    stream.update_value(static_cast<std::uint32_t>(resources.count()));
    for (ResourceId id = 0; id < resources.count(); ++id) {
        const bool present = resources.contains(id);
        stream.update_value(static_cast<std::uint8_t>(present ? 1U : 0U));
        if (present) {
            stream.update(resources.bytes(id), resources.registry().info(id).size);
        }
    }
}

}

std::uint64_t World::state_hash() const noexcept {
    core::Hash64Stream stream;
    stream.update_value(seed_);
    stream.update_value(tick_);
    hash_entity_table(stream, entities_);
    stream.update_value(static_cast<std::uint32_t>(archetypes_.size()));
    for (const auto& archetype : archetypes_) {
        hash_archetype(stream, *archetype);
    }
    hash_resources(stream, resources_);
    return stream.digest();
}

}
