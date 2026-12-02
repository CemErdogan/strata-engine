#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "strata/ecs/command_key.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/query_terms.h"

namespace strata::ecs {

struct ChunkVisit {
    std::uint32_t loop = 0;
    std::uint32_t ordinal = 0;
    std::uint32_t worker = 0;
};

template <typename... Terms>
class ChunkView {
public:
    ChunkView(std::uint32_t archetype, std::uint32_t chunk, std::uint32_t size, const Entity* entities,
              const std::array<std::byte*, sizeof...(Terms)>& columns, ChunkVisit visit = {}) noexcept
        : archetype_(archetype), chunk_(chunk), size_(size), entities_(entities), columns_(columns), visit_(visit) {}

    std::uint32_t archetype_index() const noexcept { return archetype_; }
    std::uint32_t chunk_index() const noexcept { return chunk_; }
    std::uint32_t chunk_ordinal() const noexcept { return visit_.ordinal; }
    std::uint32_t loop_ordinal() const noexcept { return visit_.loop; }
    std::uint32_t worker_index() const noexcept { return visit_.worker; }
    std::uint32_t size() const noexcept { return size_; }
    std::span<const Entity> entities() const noexcept { return {entities_, size_}; }
    Entity entity(std::uint32_t row) const noexcept { return entities_[row]; }

    CommandKey command_key(std::uint32_t system, std::uint32_t row) const noexcept {
        return CommandKey{system, visit_.loop, archetype_, chunk_, row};
    }

    template <DataComponent T>
    std::span<const T> read() const noexcept {
        constexpr std::size_t term = detail::readable_term_index<T, Terms...>();
        static_assert(term < sizeof...(Terms), "component is not declared as Read or Write in this query");
        return {reinterpret_cast<const T*>(columns_[term]), size_};
    }

    template <DataComponent T>
    std::span<T> write() const noexcept {
        constexpr std::size_t term = detail::writable_term_index<T, Terms...>();
        static_assert(term < sizeof...(Terms), "component is not declared as Write in this query");
        return {reinterpret_cast<T*>(columns_[term]), size_};
    }

private:
    std::uint32_t archetype_;
    std::uint32_t chunk_;
    std::uint32_t size_;
    const Entity* entities_;
    std::array<std::byte*, sizeof...(Terms)> columns_;
    ChunkVisit visit_;
};

}
