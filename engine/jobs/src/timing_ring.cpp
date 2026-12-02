#include "strata/jobs/timing_ring.h"

#include "strata/core/assertion.h"

namespace strata::jobs {

TimingRing::TimingRing(std::uint32_t capacity_log2) : mask_(0) {
    STRATA_ASSERT_MSG(capacity_log2 >= 1 && capacity_log2 <= 24,
                      "timing ring capacity must be between 2 and 2^24 events");
    const std::uint64_t capacity = std::uint64_t{1} << capacity_log2;
    slots_ = std::make_unique<Slot[]>(static_cast<std::size_t>(capacity));
    mask_ = capacity - 1;
}

void TimingRing::record(const TimingEvent& event) noexcept {
    const std::uint64_t index = head_.load(std::memory_order_relaxed);
    Slot& slot = slots_[static_cast<std::size_t>(index & mask_)];
    slot.sequence.store(2 * index + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    slot.label.store(event.label, std::memory_order_relaxed);
    slot.worker.store(event.worker, std::memory_order_relaxed);
    slot.begin_ns.store(event.begin_ns, std::memory_order_relaxed);
    slot.end_ns.store(event.end_ns, std::memory_order_relaxed);
    slot.sequence.store(2 * index + 2, std::memory_order_release);
    head_.store(index + 1, std::memory_order_release);
}

TimingReadResult TimingRing::read(std::uint64_t& cursor, std::span<TimingEvent> out) const noexcept {
    TimingReadResult result;
    const std::uint64_t head = head_.load(std::memory_order_acquire);
    if (cursor > head) {
        cursor = head;
    }
    const std::uint64_t capacity = mask_ + 1;
    if (head - cursor > capacity) {
        result.dropped += head - capacity - cursor;
        cursor = head - capacity;
    }
    while (cursor < head && result.copied < out.size()) {
        const Slot& slot = slots_[static_cast<std::size_t>(cursor & mask_)];
        const std::uint64_t expected = 2 * cursor + 2;
        const std::uint64_t before = slot.sequence.load(std::memory_order_acquire);
        TimingEvent event;
        event.label = slot.label.load(std::memory_order_relaxed);
        event.worker = slot.worker.load(std::memory_order_relaxed);
        event.begin_ns = slot.begin_ns.load(std::memory_order_relaxed);
        event.end_ns = slot.end_ns.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        const std::uint64_t after = slot.sequence.load(std::memory_order_relaxed);
        if (before == expected && after == expected) {
            out[result.copied] = event;
            ++result.copied;
        } else {
            ++result.dropped;
        }
        ++cursor;
    }
    return result;
}

}
