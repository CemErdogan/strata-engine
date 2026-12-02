#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "strata/core/assertion.h"
#include "strata/jobs/index_range.h"
#include "strata/jobs/job_label.h"
#include "strata/jobs/join_counter.h"
#include "strata/jobs/scheduler.h"
#include "strata/jobs/task.h"
#include "strata/jobs/task_context.h"

namespace strata::jobs {

template <typename Body>
concept RangeBody = std::is_invocable_v<Body&, IndexRange, TaskContext> ||
                    std::is_invocable_v<Body&, IndexRange, std::uint32_t>;

namespace detail {

template <typename Body>
struct RangeJob {
    Body* body;
    std::size_t grain;
    JobLabel label;
};

template <typename Body>
struct RangeNode {
    const RangeJob<Body>* job;
    IndexRange range;
};

template <typename Body>
void invoke_leaf(const RangeJob<Body>& job, IndexRange leaf, TaskContext context) {
    Scheduler& scheduler = context.scheduler();
    const bool timed = scheduler.timing_enabled();
    const std::uint64_t begin_ns = timed ? scheduler.timestamp_ns() : 0;
    if constexpr (std::is_invocable_v<Body&, IndexRange, TaskContext>) {
        (*job.body)(leaf, context);
    } else {
        (*job.body)(leaf, context.worker_index());
    }
    if (timed) {
        scheduler.record_timing(context.worker_index(), job.label, begin_ns);
    }
}

template <typename Body>
void split_range(const RangeJob<Body>& job, IndexRange range, TaskContext context);

template <typename Body>
void run_range_node(void* payload, TaskContext context) {
    const RangeNode<Body>& node = *static_cast<const RangeNode<Body>*>(payload);
    split_range(*node.job, node.range, context);
}

template <typename Body>
void split_range(const RangeJob<Body>& job, IndexRange range, TaskContext context) {
    const std::size_t leaves = leaf_count(range, job.grain);
    if (leaves <= 1) {
        invoke_leaf(job, range, context);
        return;
    }
    const std::size_t middle = range.begin + (leaves / 2) * job.grain;
    RangeNode<Body> right_node{&job, IndexRange{middle, range.end}};
    JoinCounter right_join;
    right_join.add(1);
    Task right_task{&run_range_node<Body>, &right_node, &right_join};
    context.scheduler().push(context.worker_index(), right_task);
    split_range(job, IndexRange{range.begin, middle}, context);
    context.scheduler().wait_until_done(context.worker_index(), right_join);
}

}

template <typename Body>
    requires RangeBody<std::remove_reference_t<Body>>
void parallel_for(TaskContext context, IndexRange range, std::size_t grain, Body&& body,
                  JobLabel label = {}) {
    STRATA_ASSERT_MSG(grain > 0, "parallel_for grain must be positive");
    if (range.empty()) {
        return;
    }
    using BodyType = std::remove_reference_t<Body>;
    const detail::RangeJob<BodyType> job{&body, grain, label};
    const std::size_t leaves = leaf_count(range, grain);
    if (context.thread_count() == 1 || leaves == 1) {
        for (std::size_t index = 0; index < leaves; ++index) {
            detail::invoke_leaf(job, leaf_range(range, grain, index), context);
        }
        return;
    }
    context.scheduler().wake_sleeping_workers();
    detail::split_range(job, range, context);
}

}
