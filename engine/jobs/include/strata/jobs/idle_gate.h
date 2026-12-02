#pragma once

#include <atomic>
#include <cstdint>

namespace strata::jobs {

class IdleGate {
public:
    IdleGate() = default;
    IdleGate(const IdleGate&) = delete;
    IdleGate& operator=(const IdleGate&) = delete;

    std::uint32_t announce_sleep() noexcept;
    void withdraw_sleep() noexcept;
    void sleep(std::uint32_t key) noexcept;

    void wake_one() noexcept;
    void wake_all() noexcept;
    void wake_all_unconditionally() noexcept;
    std::uint32_t sleeper_count() const noexcept { return sleepers_.load(std::memory_order_seq_cst); }

private:
    alignas(64) std::atomic<std::uint32_t> epoch_{0};
    alignas(64) std::atomic<std::uint32_t> sleepers_{0};
};

}
