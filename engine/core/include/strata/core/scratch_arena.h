#pragma once

#include <cstddef>

#include "strata/core/linear_arena.h"

namespace strata::core {

class alignas(64) ScratchArena {
public:
    class Scope {
    public:
        explicit Scope(ScratchArena& arena) noexcept : arena_(&arena), marker_(arena.arena_.mark()) {}
        ~Scope() { arena_->arena_.rewind(marker_); }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        ScratchArena* arena_;
        std::size_t marker_;
    };

    explicit ScratchArena(std::size_t capacity_bytes) : arena_(capacity_bytes) {}

    LinearArena& arena() noexcept { return arena_; }
    const LinearArena& arena() const noexcept { return arena_; }
    void reset() noexcept { arena_.reset(); }

private:
    LinearArena arena_;
};

}
