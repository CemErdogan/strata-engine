#include "strata/core/worker_scratch.h"

#include "strata/core/assertion.h"

namespace strata::core {

WorkerScratch::WorkerScratch(std::size_t worker_count, std::size_t capacity_bytes_per_worker) {
    STRATA_ASSERT(worker_count > 0);
    arenas_.reserve(worker_count);
    for (std::size_t index = 0; index < worker_count; ++index) {
        arenas_.emplace_back(capacity_bytes_per_worker);
    }
}

ScratchArena& WorkerScratch::for_worker(std::size_t worker_index) noexcept {
    STRATA_ASSERT(worker_index < arenas_.size());
    return arenas_[worker_index];
}

void WorkerScratch::reset_all() noexcept {
    for (ScratchArena& arena : arenas_) {
        arena.reset();
    }
}

}
