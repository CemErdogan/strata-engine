#include "strata/jobs/idle_gate.h"

namespace strata::jobs {

std::uint32_t IdleGate::announce_sleep() noexcept {
    const std::uint32_t key = epoch_.load(std::memory_order_acquire);
    sleepers_.fetch_add(1, std::memory_order_seq_cst);
    return key;
}

void IdleGate::withdraw_sleep() noexcept {
    sleepers_.fetch_sub(1, std::memory_order_seq_cst);
}

void IdleGate::sleep(std::uint32_t key) noexcept {
    epoch_.wait(key, std::memory_order_acquire);
    sleepers_.fetch_sub(1, std::memory_order_seq_cst);
}

void IdleGate::wake_one() noexcept {
    if (sleepers_.load(std::memory_order_seq_cst) == 0) {
        return;
    }
    epoch_.fetch_add(1, std::memory_order_seq_cst);
    epoch_.notify_one();
}

void IdleGate::wake_all() noexcept {
    if (sleepers_.load(std::memory_order_seq_cst) == 0) {
        return;
    }
    wake_all_unconditionally();
}

void IdleGate::wake_all_unconditionally() noexcept {
    epoch_.fetch_add(1, std::memory_order_seq_cst);
    epoch_.notify_all();
}

}
