#include "strata/jobs/task_group.h"

namespace strata::jobs {

TaskGroup::~TaskGroup() {
    wait();
}

void TaskGroup::wait() noexcept {
    if (context_.thread_count() == 1) {
        return;
    }
    context_.scheduler().wait_until_done(context_.worker_index(), join_);
    release_entries();
}

void TaskGroup::run_entry(void* payload, TaskContext context) {
    Entry& entry = *static_cast<Entry*>(payload);
    Scheduler& scheduler = context.scheduler();
    const bool timed = scheduler.timing_enabled();
    const std::uint64_t begin_ns = timed ? scheduler.timestamp_ns() : 0;
    entry.function(context);
    if (timed) {
        scheduler.record_timing(context.worker_index(), entry.label, begin_ns);
    }
}

TaskGroup::Entry& TaskGroup::allocate_entry() {
    const std::size_t block_index = used_entries_ / entries_per_block;
    if (block_index == blocks_.size()) {
        blocks_.push_back(std::make_unique<Block>());
    }
    Entry& entry = blocks_[block_index]->entries[used_entries_ % entries_per_block];
    ++used_entries_;
    return entry;
}

void TaskGroup::submit(Entry& entry) noexcept {
    entry.task = Task{&TaskGroup::run_entry, &entry, &join_};
    join_.add(1);
    context_.scheduler().push(context_.worker_index(), entry.task);
}

void TaskGroup::release_entries() noexcept {
    for (std::size_t index = 0; index < used_entries_; ++index) {
        blocks_[index / entries_per_block]->entries[index % entries_per_block].function = {};
    }
    used_entries_ = 0;
}

}
