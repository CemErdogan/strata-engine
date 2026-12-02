#include "strata/jobs/join_counter.h"

#include "strata/core/assertion.h"

namespace strata::jobs {

bool JoinCounter::try_register_waiter(std::uint32_t worker) noexcept {
    const std::uint64_t tag = static_cast<std::uint64_t>(worker) + 1;
    std::uint64_t current = state_.load(std::memory_order_acquire);
    while (pending_of(current) != 0) {
        const std::uint64_t desired = (tag << 32) | pending_of(current);
        if (state_.compare_exchange_weak(current, desired, std::memory_order_acq_rel,
                                         std::memory_order_acquire)) {
            return true;
        }
    }
    return false;
}

std::uint32_t JoinCounter::complete_one() noexcept {
    const std::uint64_t previous = state_.fetch_sub(1, std::memory_order_acq_rel);
    STRATA_ASSERT_MSG(pending_of(previous) != 0, "join counter completed more tasks than added");
    const std::uint64_t tag = previous >> 32;
    if (pending_of(previous) == 1 && tag != 0) {
        return static_cast<std::uint32_t>(tag - 1);
    }
    return no_waiter;
}

void JoinCounter::clear_waiter() noexcept {
    state_.fetch_and(pending_mask, std::memory_order_relaxed);
}

}
