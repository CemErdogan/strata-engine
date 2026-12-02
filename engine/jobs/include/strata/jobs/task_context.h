#pragma once

#include <cstdint>

#include "strata/jobs/scheduler.h"

namespace strata::jobs {

class TaskContext {
public:
    TaskContext(Scheduler& scheduler, std::uint32_t worker) noexcept
        : scheduler_(&scheduler), worker_(worker) {}

    std::uint32_t worker_index() const noexcept { return worker_; }
    std::uint32_t thread_count() const noexcept { return scheduler_->thread_count(); }
    Scheduler& scheduler() const noexcept { return *scheduler_; }

private:
    Scheduler* scheduler_;
    std::uint32_t worker_;
};

}
