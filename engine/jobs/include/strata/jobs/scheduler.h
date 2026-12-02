#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include "strata/jobs/idle_gate.h"
#include "strata/jobs/job_label.h"
#include "strata/jobs/join_counter.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/task.h"
#include "strata/jobs/timing_ring.h"
#include "strata/jobs/work_deque.h"

namespace strata::jobs {

class Scheduler {
public:
    static constexpr std::uint32_t max_thread_count = 256;

    explicit Scheduler(const PoolOptions& options);
    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    std::uint32_t thread_count() const noexcept { return thread_count_; }

    void push(std::uint32_t worker, Task& task) noexcept;
    void wake_sleeping_workers() noexcept;
    void wait_until_done(std::uint32_t worker, JoinCounter& join) noexcept;
    void execute(Task& task, std::uint32_t worker) noexcept;

    void begin_external_drive() noexcept;
    void end_external_drive() noexcept;

    bool timing_enabled() const noexcept { return timing_enabled_.load(std::memory_order_relaxed); }
    void set_timing_enabled(bool enabled) noexcept {
        timing_enabled_.store(enabled, std::memory_order_relaxed);
    }
    std::uint64_t timestamp_ns() const noexcept;
    void record_timing(std::uint32_t worker, JobLabel label, std::uint64_t begin_ns) noexcept;
    const TimingRing& timing_ring(std::uint32_t worker) const noexcept;

    std::uint32_t sleeping_worker_count() const noexcept { return idle_.sleeper_count(); }

private:
    struct alignas(64) Context {
        explicit Context(std::size_t deque_capacity) : deque(deque_capacity) {}

        WorkDeque deque;
        std::uint32_t victim_offset = 0;
    };

    bool run_one(std::uint32_t worker) noexcept;
    Task* steal_for(std::uint32_t worker) noexcept;
    bool spin_for_work(std::uint32_t worker, const JoinCounter* join) noexcept;
    bool any_work_visible() const noexcept;
    void worker_main(std::uint32_t worker) noexcept;

    std::uint32_t thread_count_;
    std::uint32_t spin_rounds_;
    std::uint32_t yield_rounds_;
    std::vector<std::unique_ptr<Context>> contexts_;
    std::vector<std::unique_ptr<TimingRing>> rings_;
    IdleGate idle_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> timing_enabled_{true};
    std::atomic<bool> externally_driven_{false};
    std::vector<std::jthread> threads_;
};

}
