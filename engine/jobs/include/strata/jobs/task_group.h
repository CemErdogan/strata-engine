#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

#include "strata/core/move_only_function.h"
#include "strata/jobs/job_label.h"
#include "strata/jobs/join_counter.h"
#include "strata/jobs/task.h"
#include "strata/jobs/task_context.h"

namespace strata::jobs {

template <typename Callable>
concept GroupCallable = std::is_invocable_v<Callable&, TaskContext> || std::is_invocable_v<Callable&>;

class TaskGroup {
public:
    explicit TaskGroup(TaskContext context) noexcept : context_(context) {}
    ~TaskGroup();

    TaskGroup(const TaskGroup&) = delete;
    TaskGroup& operator=(const TaskGroup&) = delete;
    TaskGroup(TaskGroup&&) = delete;
    TaskGroup& operator=(TaskGroup&&) = delete;

    template <typename Callable>
        requires GroupCallable<std::remove_cvref_t<Callable>>
    void run(Callable&& callable, JobLabel label = {}) {
        if (context_.thread_count() == 1) {
            run_inline(callable, label);
            return;
        }
        Entry& entry = allocate_entry();
        if constexpr (std::is_invocable_v<std::remove_cvref_t<Callable>&, TaskContext>) {
            entry.function = std::forward<Callable>(callable);
        } else {
            entry.function = [inner = std::forward<Callable>(callable)](TaskContext) mutable {
                inner();
            };
        }
        entry.label = label;
        submit(entry);
    }

    void wait() noexcept;
    TaskContext context() const noexcept { return context_; }

private:
    static constexpr std::size_t entries_per_block = 64;

    struct Entry {
        Task task;
        core::MoveOnlyFunction<void(TaskContext)> function;
        JobLabel label;
    };

    struct Block {
        std::array<Entry, entries_per_block> entries;
    };

    template <typename Callable>
    void run_inline(Callable& callable, JobLabel label) {
        Scheduler& scheduler = context_.scheduler();
        const bool timed = scheduler.timing_enabled();
        const std::uint64_t begin_ns = timed ? scheduler.timestamp_ns() : 0;
        if constexpr (std::is_invocable_v<std::remove_cvref_t<Callable>&, TaskContext>) {
            callable(context_);
        } else {
            callable();
        }
        if (timed) {
            scheduler.record_timing(context_.worker_index(), label, begin_ns);
        }
    }

    static void run_entry(void* payload, TaskContext context);
    Entry& allocate_entry();
    void submit(Entry& entry) noexcept;
    void release_entries() noexcept;

    TaskContext context_;
    JoinCounter join_;
    std::vector<std::unique_ptr<Block>> blocks_;
    std::size_t used_entries_ = 0;
};

}
