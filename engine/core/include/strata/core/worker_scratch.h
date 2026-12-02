#pragma once

#include <cstddef>
#include <vector>

#include "strata/core/scratch_arena.h"

namespace strata::core {

class WorkerScratch {
public:
    WorkerScratch(std::size_t worker_count, std::size_t capacity_bytes_per_worker);

    ScratchArena& for_worker(std::size_t worker_index) noexcept;
    std::size_t worker_count() const noexcept { return arenas_.size(); }
    void reset_all() noexcept;

private:
    std::vector<ScratchArena> arenas_;
};

}
