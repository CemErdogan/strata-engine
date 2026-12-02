#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

#include "strata/jobs/index_range.h"
#include "strata/jobs/job_label.h"
#include "strata/jobs/parallel_for.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/scheduler.h"
#include "strata/jobs/task_context.h"
#include "strata/jobs/timing_ring.h"

namespace strata::jobs {

class ThreadPool {
public:
    explicit ThreadPool(std::uint32_t thread_count);
    explicit ThreadPool(const PoolOptions& options);
    ~ThreadPool();

    ThreadPool(ThreadPool&&) noexcept;
    ThreadPool& operator=(ThreadPool&&) noexcept;
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    std::uint32_t thread_count() const noexcept { return scheduler_->thread_count(); }
    std::uint32_t worker_thread_count() const noexcept { return thread_count() - 1; }

    template <typename Callable>
        requires std::is_invocable_v<Callable&, TaskContext>
    decltype(auto) enter(Callable&& callable) {
        DriveGuard guard(*scheduler_);
        return callable(TaskContext(*scheduler_, 0));
    }

    template <typename Body>
        requires RangeBody<std::remove_reference_t<Body>>
    void parallel_for(IndexRange range, std::size_t grain, Body&& body, JobLabel label = {}) {
        DriveGuard guard(*scheduler_);
        jobs::parallel_for(TaskContext(*scheduler_, 0), range, grain, std::forward<Body>(body),
                           label);
    }

    bool timing_enabled() const noexcept { return scheduler_->timing_enabled(); }
    void set_timing_enabled(bool enabled) noexcept { scheduler_->set_timing_enabled(enabled); }
    const TimingRing& timing_ring(std::uint32_t worker) const noexcept {
        return scheduler_->timing_ring(worker);
    }

    Scheduler& scheduler() noexcept { return *scheduler_; }

private:
    class DriveGuard {
    public:
        explicit DriveGuard(Scheduler& scheduler) noexcept : scheduler_(&scheduler) {
            scheduler_->begin_external_drive();
        }
        ~DriveGuard() { scheduler_->end_external_drive(); }
        DriveGuard(const DriveGuard&) = delete;
        DriveGuard& operator=(const DriveGuard&) = delete;

    private:
        Scheduler* scheduler_;
    };

    std::unique_ptr<Scheduler> scheduler_;
};

}
