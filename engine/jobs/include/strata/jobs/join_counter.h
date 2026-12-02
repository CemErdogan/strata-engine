#pragma once

#include <atomic>
#include <cstdint>

namespace strata::jobs {

class JoinCounter {
public:
    static constexpr std::uint32_t no_waiter = 0xFFFFFFFFu;

    JoinCounter() = default;
    JoinCounter(const JoinCounter&) = delete;
    JoinCounter& operator=(const JoinCounter&) = delete;

    void add(std::uint32_t count) noexcept {
        state_.fetch_add(count, std::memory_order_relaxed);
    }

    bool is_done() const noexcept {
        return pending_of(state_.load(std::memory_order_acquire)) == 0;
    }

    bool try_register_waiter(std::uint32_t worker) noexcept;
    std::uint32_t complete_one() noexcept;
    void clear_waiter() noexcept;

private:
    static constexpr std::uint64_t pending_mask = 0xFFFFFFFFull;

    static constexpr std::uint64_t pending_of(std::uint64_t state) noexcept {
        return state & pending_mask;
    }

    std::atomic<std::uint64_t> state_{0};
};

}
