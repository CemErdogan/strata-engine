#include "strata/jobs/scheduler.h"

#include <pthread.h>

#include <chrono>
#include <cstdio>

#include "strata/core/assertion.h"
#include "strata/jobs/task_context.h"

namespace strata::jobs {

namespace {

void relax_cpu() noexcept {
#if defined(__aarch64__)
    __builtin_arm_isb(15);
#elif defined(__x86_64__)
    __builtin_ia32_pause();
#endif
}

void name_worker_thread(std::uint32_t worker) noexcept {
    char name[32];
    std::snprintf(name, sizeof(name), "strata-worker-%u", worker);
    pthread_setname_np(name);
}

}

Scheduler::Scheduler(const PoolOptions& options)
    : thread_count_(options.thread_count), spin_rounds_(options.spin_rounds),
      yield_rounds_(options.yield_rounds) {
    STRATA_ASSERT_MSG(thread_count_ >= 1 && thread_count_ <= max_thread_count,
                      "thread count must be between 1 and 256");
    timing_enabled_.store(options.record_timing, std::memory_order_relaxed);
    contexts_.reserve(thread_count_);
    rings_.reserve(thread_count_);
    for (std::uint32_t worker = 0; worker < thread_count_; ++worker) {
        contexts_.push_back(std::make_unique<Context>(options.deque_capacity));
        contexts_.back()->victim_offset = worker;
        rings_.push_back(std::make_unique<TimingRing>(options.timing_capacity_log2));
    }
    threads_.reserve(thread_count_ - 1);
    for (std::uint32_t worker = 1; worker < thread_count_; ++worker) {
        threads_.emplace_back([this, worker] { worker_main(worker); });
    }
}

Scheduler::~Scheduler() {
    STRATA_ASSERT_MSG(!externally_driven_.load(std::memory_order_acquire),
                      "scheduler destroyed while a caller is still inside it");
    stopping_.store(true, std::memory_order_seq_cst);
    idle_.wake_all_unconditionally();
    threads_.clear();
}

void Scheduler::push(std::uint32_t worker, Task& task) noexcept {
    contexts_[worker]->deque.push(&task);
    idle_.wake_one();
}

void Scheduler::wake_sleeping_workers() noexcept {
    idle_.wake_all();
}

void Scheduler::execute(Task& task, std::uint32_t worker) noexcept {
    JoinCounter* join = task.join;
    task.entry(task.payload, TaskContext(*this, worker));
    const std::uint32_t waiter = join->complete_one();
    if (waiter != JoinCounter::no_waiter) {
        idle_.wake_all_unconditionally();
    }
}

Task* Scheduler::steal_for(std::uint32_t worker) noexcept {
    if (thread_count_ == 1) {
        return nullptr;
    }
    Context& self = *contexts_[worker];
    bool contended = true;
    while (contended) {
        contended = false;
        for (std::uint32_t step = 0; step < thread_count_; ++step) {
            const std::uint32_t victim = (self.victim_offset + step) % thread_count_;
            if (victim == worker) {
                continue;
            }
            const StealResult result = contexts_[victim]->deque.steal();
            if (result.status == StealStatus::taken) {
                self.victim_offset = victim;
                return result.task;
            }
            if (result.status == StealStatus::lost_race) {
                contended = true;
            }
        }
    }
    return nullptr;
}

bool Scheduler::run_one(std::uint32_t worker) noexcept {
    Task* task = contexts_[worker]->deque.pop();
    if (task == nullptr) {
        task = steal_for(worker);
    }
    if (task == nullptr) {
        return false;
    }
    execute(*task, worker);
    return true;
}

bool Scheduler::spin_for_work(std::uint32_t worker, const JoinCounter* join) noexcept {
    for (std::uint32_t round = 0; round < spin_rounds_; ++round) {
        if (join != nullptr && join->is_done()) {
            return true;
        }
        if (run_one(worker)) {
            return true;
        }
        relax_cpu();
    }
    for (std::uint32_t round = 0; round < yield_rounds_; ++round) {
        if (join != nullptr && join->is_done()) {
            return true;
        }
        if (run_one(worker)) {
            return true;
        }
        std::this_thread::yield();
    }
    return false;
}

bool Scheduler::any_work_visible() const noexcept {
    for (const std::unique_ptr<Context>& context : contexts_) {
        if (!context->deque.appears_empty()) {
            return true;
        }
    }
    return false;
}

void Scheduler::wait_until_done(std::uint32_t worker, JoinCounter& join) noexcept {
    while (!join.is_done()) {
        if (run_one(worker)) {
            continue;
        }
        STRATA_ASSERT_MSG(thread_count_ > 1, "single-thread join waits on work that does not exist");
        if (spin_for_work(worker, &join)) {
            continue;
        }
        const std::uint32_t key = idle_.announce_sleep();
        if (!join.try_register_waiter(worker)) {
            idle_.withdraw_sleep();
            break;
        }
        if (any_work_visible()) {
            idle_.withdraw_sleep();
            continue;
        }
        idle_.sleep(key);
    }
    join.clear_waiter();
}

void Scheduler::worker_main(std::uint32_t worker) noexcept {
    name_worker_thread(worker);
    while (!stopping_.load(std::memory_order_acquire)) {
        if (run_one(worker)) {
            continue;
        }
        if (spin_for_work(worker, nullptr)) {
            continue;
        }
        const std::uint32_t key = idle_.announce_sleep();
        if (stopping_.load(std::memory_order_seq_cst) || any_work_visible()) {
            idle_.withdraw_sleep();
            continue;
        }
        idle_.sleep(key);
    }
}

void Scheduler::begin_external_drive() noexcept {
    const bool already_driven = externally_driven_.exchange(true, std::memory_order_acq_rel);
    STRATA_ASSERT_MSG(!already_driven,
                      "only one external thread may drive a pool at a time and not reentrantly");
}

void Scheduler::end_external_drive() noexcept {
    externally_driven_.store(false, std::memory_order_release);
}

std::uint64_t Scheduler::timestamp_ns() const noexcept {
    const auto since_epoch = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(since_epoch).count());
}

void Scheduler::record_timing(std::uint32_t worker, JobLabel label,
                              std::uint64_t begin_ns) noexcept {
    rings_[worker]->record(TimingEvent{label.id, worker, begin_ns, timestamp_ns()});
}

const TimingRing& Scheduler::timing_ring(std::uint32_t worker) const noexcept {
    STRATA_ASSERT(worker < thread_count_);
    return *rings_[worker];
}

}
