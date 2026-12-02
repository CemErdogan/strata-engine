#include "strata/jobs/work_deque.h"

#include <bit>

#include "strata/core/assertion.h"

namespace strata::jobs {

WorkDeque::Buffer::Buffer(std::size_t capacity)
    : capacity_(capacity), mask_(capacity - 1),
      slots_(std::make_unique<std::atomic<Task*>[]>(capacity)) {}

Task* WorkDeque::Buffer::load(std::int64_t index) const noexcept {
    return slots_[static_cast<std::size_t>(index) & mask_].load(std::memory_order_relaxed);
}

void WorkDeque::Buffer::store(std::int64_t index, Task* task) noexcept {
    slots_[static_cast<std::size_t>(index) & mask_].store(task, std::memory_order_relaxed);
}

WorkDeque::WorkDeque(std::size_t initial_capacity) {
    STRATA_ASSERT_MSG(initial_capacity >= 2 && std::has_single_bit(initial_capacity),
                      "deque capacity must be a power of two of at least 2");
    buffers_.push_back(std::make_unique<Buffer>(initial_capacity));
    buffer_.store(buffers_.back().get(), std::memory_order_relaxed);
}

void WorkDeque::push(Task* task) noexcept {
    const std::int64_t bottom = bottom_.load(std::memory_order_relaxed);
    const std::int64_t top = top_.load(std::memory_order_acquire);
    Buffer* buffer = buffer_.load(std::memory_order_relaxed);
    if (bottom - top > static_cast<std::int64_t>(buffer->capacity()) - 1) {
        buffer = grow(buffer, top, bottom);
    }
    buffer->store(bottom, task);
    bottom_.store(bottom + 1, std::memory_order_seq_cst);
}

Task* WorkDeque::pop() noexcept {
    const std::int64_t bottom = bottom_.load(std::memory_order_relaxed) - 1;
    Buffer* buffer = buffer_.load(std::memory_order_relaxed);
    bottom_.store(bottom, std::memory_order_seq_cst);
    std::int64_t top = top_.load(std::memory_order_seq_cst);
    if (top > bottom) {
        bottom_.store(bottom + 1, std::memory_order_seq_cst);
        return nullptr;
    }
    Task* task = buffer->load(bottom);
    if (top == bottom) {
        if (!top_.compare_exchange_strong(top, top + 1, std::memory_order_seq_cst,
                                          std::memory_order_relaxed)) {
            task = nullptr;
        }
        bottom_.store(bottom + 1, std::memory_order_seq_cst);
    }
    return task;
}

StealResult WorkDeque::steal() noexcept {
    std::int64_t top = top_.load(std::memory_order_seq_cst);
    const std::int64_t bottom = bottom_.load(std::memory_order_seq_cst);
    if (top >= bottom) {
        return StealResult{StealStatus::empty, nullptr};
    }
    const Buffer* buffer = buffer_.load(std::memory_order_acquire);
    Task* task = buffer->load(top);
    if (!top_.compare_exchange_strong(top, top + 1, std::memory_order_seq_cst,
                                      std::memory_order_relaxed)) {
        return StealResult{StealStatus::lost_race, nullptr};
    }
    return StealResult{StealStatus::taken, task};
}

bool WorkDeque::appears_empty() const noexcept {
    const std::int64_t top = top_.load(std::memory_order_seq_cst);
    const std::int64_t bottom = bottom_.load(std::memory_order_seq_cst);
    return top >= bottom;
}

std::size_t WorkDeque::capacity() const noexcept {
    return buffer_.load(std::memory_order_relaxed)->capacity();
}

WorkDeque::Buffer* WorkDeque::grow(Buffer* current, std::int64_t top, std::int64_t bottom) {
    auto bigger = std::make_unique<Buffer>(current->capacity() * 2);
    for (std::int64_t index = top; index < bottom; ++index) {
        bigger->store(index, current->load(index));
    }
    Buffer* published = bigger.get();
    buffers_.push_back(std::move(bigger));
    buffer_.store(published, std::memory_order_release);
    return published;
}

}
