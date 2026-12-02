#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "strata/jobs/task.h"

namespace strata::jobs {

enum class StealStatus { empty, lost_race, taken };

struct StealResult {
    StealStatus status = StealStatus::empty;
    Task* task = nullptr;
};

class WorkDeque {
public:
    explicit WorkDeque(std::size_t initial_capacity);

    WorkDeque(const WorkDeque&) = delete;
    WorkDeque& operator=(const WorkDeque&) = delete;

    void push(Task* task) noexcept;
    Task* pop() noexcept;
    StealResult steal() noexcept;

    bool appears_empty() const noexcept;
    std::size_t capacity() const noexcept;
    std::size_t retired_buffer_count() const noexcept { return buffers_.size() - 1; }

private:
    class Buffer {
    public:
        explicit Buffer(std::size_t capacity);

        std::size_t capacity() const noexcept { return capacity_; }
        Task* load(std::int64_t index) const noexcept;
        void store(std::int64_t index, Task* task) noexcept;

    private:
        std::size_t capacity_;
        std::size_t mask_;
        std::unique_ptr<std::atomic<Task*>[]> slots_;
    };

    Buffer* grow(Buffer* current, std::int64_t top, std::int64_t bottom);

    alignas(64) std::atomic<std::int64_t> top_{0};
    alignas(64) std::atomic<std::int64_t> bottom_{0};
    std::atomic<Buffer*> buffer_{nullptr};
    std::vector<std::unique_ptr<Buffer>> buffers_;
};

}
