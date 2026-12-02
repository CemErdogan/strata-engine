#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "strata/jobs/timing_event.h"

namespace strata::jobs {

struct TimingReadResult {
    std::size_t copied = 0;
    std::uint64_t dropped = 0;
};

class TimingRing {
public:
    explicit TimingRing(std::uint32_t capacity_log2);

    TimingRing(const TimingRing&) = delete;
    TimingRing& operator=(const TimingRing&) = delete;

    void record(const TimingEvent& event) noexcept;

    TimingReadResult read(std::uint64_t& cursor, std::span<TimingEvent> out) const noexcept;
    std::uint64_t written() const noexcept { return head_.load(std::memory_order_acquire); }
    std::size_t capacity() const noexcept { return static_cast<std::size_t>(mask_ + 1); }

private:
    struct Slot {
        std::atomic<std::uint64_t> sequence{0};
        std::atomic<std::uint32_t> label{0};
        std::atomic<std::uint32_t> worker{0};
        std::atomic<std::uint64_t> begin_ns{0};
        std::atomic<std::uint64_t> end_ns{0};
    };

    std::unique_ptr<Slot[]> slots_;
    std::uint64_t mask_;
    alignas(64) std::atomic<std::uint64_t> head_{0};
};

}
