#include "strata/ecs/scheduler.h"

#include "strata/core/assertion.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/task_group.h"

namespace strata::ecs {

namespace {

constexpr std::uint32_t inline_pool_timing_capacity_log2 = 4;

jobs::PoolOptions inline_pool_options() {
    jobs::PoolOptions options;
    options.thread_count = 1;
    options.record_timing = false;
    options.timing_capacity_log2 = inline_pool_timing_capacity_log2;
    return options;
}

}

Scheduler::Scheduler() = default;
Scheduler::~Scheduler() = default;
Scheduler::Scheduler(Scheduler&&) noexcept = default;
Scheduler& Scheduler::operator=(Scheduler&&) noexcept = default;

std::uint32_t Scheduler::add_entry(std::string_view name, const SystemAccess& access,
                                   core::MoveOnlyFunction<void(SystemContext&)> body) {
    const std::uint32_t index = static_cast<std::uint32_t>(infos_.size());
    infos_.push_back(SystemInfo{std::string(name), access, 0});
    bodies_.push_back(std::move(body));
    std::vector<SystemAccess> accesses;
    accesses.reserve(infos_.size());
    for (const SystemInfo& info : infos_) {
        accesses.push_back(info.access);
    }
    layout_ = build_schedule_layout(accesses);
    return index;
}

void Scheduler::copy_run_versions(std::vector<std::uint64_t>& out) const {
    out.clear();
    for (const SystemInfo& info : infos_) {
        out.push_back(info.last_run_version);
    }
}

void Scheduler::restore_run_versions(std::span<const std::uint64_t> versions) noexcept {
    STRATA_ASSERT_MSG(versions.size() == infos_.size(), "a snapshot restores into a scheduler with the same systems");
    for (std::size_t index = 0; index < infos_.size(); ++index) {
        infos_[index].last_run_version = versions[index];
    }
}

void Scheduler::run(World& world) {
    if (!inline_pool_) {
        inline_pool_ = std::make_unique<jobs::ThreadPool>(inline_pool_options());
    }
    run(world, *inline_pool_);
}

void Scheduler::run(World& world, jobs::ThreadPool& pool) {
    pool.enter([this, &world](jobs::TaskContext task) { run(world, task); });
}

void Scheduler::run(World& world, jobs::ThreadPool* pool) {
    if (pool == nullptr) {
        run(world);
    } else {
        run(world, *pool);
    }
}

void Scheduler::ensure_command_buffers(const World& world, std::uint32_t thread_count) {
    if (registry_ == nullptr) {
        registry_ = &world.components();
    }
    STRATA_ASSERT_MSG(registry_ == &world.components(), "a scheduler drives exactly one world");
    while (buffers_.size() < thread_count) {
        buffers_.emplace_back(world.components(), static_cast<std::uint32_t>(buffers_.size()));
    }
}

void Scheduler::run_system(World& world, std::uint32_t index, std::uint64_t base_version, jobs::TaskContext task) {
    const std::uint64_t version = base_version + index + 1;
    SystemContext context(world, index, infos_[index].last_run_version, version, buffers_, task);
    bodies_[index](context);
    infos_[index].last_run_version = version;
}

void Scheduler::run_stage(World& world, const ScheduleStage& stage, std::uint64_t base_version,
                          jobs::TaskContext task) {
    jobs::TaskGroup group(task);
    for (const std::uint32_t index : stage.systems) {
        group.run([this, &world, index, base_version](jobs::TaskContext system_task) {
                      run_system(world, index, base_version, system_task);
                  },
                  system_job_label(index));
    }
    group.wait();
}

void Scheduler::apply_command_buffers(World& world, std::uint32_t thread_count) {
    buffer_list_.clear();
    for (std::uint32_t worker = 0; worker < thread_count; ++worker) {
        buffer_list_.push_back(&buffers_[worker]);
    }
    world.apply_commands(buffer_list_, CommandMergeRule::one_buffer_per_key);
    for (CommandBuffer& buffer : buffers_) {
        buffer.clear();
    }
}

void Scheduler::run(World& world, jobs::TaskContext task) {
    const std::uint32_t thread_count = task.thread_count();
    ensure_command_buffers(world, thread_count);
    jobs::Scheduler& jobs_scheduler = task.scheduler();
    const bool capture = timing_capture_ && jobs_scheduler.timing_enabled();
    if (capture) {
        timing_recorder_.begin(jobs_scheduler, world.tick(), last_tick_timing_);
    }
    const std::uint64_t base_version = world.change_version();
    for (std::uint32_t stage_index = 0; stage_index < layout_.stages.size(); ++stage_index) {
        const std::uint64_t stage_begin = capture ? jobs_scheduler.timestamp_ns() : 0;
        run_stage(world, layout_.stages[stage_index], base_version, task);
        if (capture) {
            last_tick_timing_.stages.push_back(StageSpan{stage_index, stage_begin, jobs_scheduler.timestamp_ns()});
        }
    }
    world.reserve_change_versions(infos_.size());
    world.begin_change_epoch();
    const std::uint64_t apply_begin = capture ? jobs_scheduler.timestamp_ns() : 0;
    apply_command_buffers(world, thread_count);
    world.advance_tick();
    if (capture) {
        last_tick_timing_.apply_begin_ns = apply_begin;
        last_tick_timing_.apply_end_ns = jobs_scheduler.timestamp_ns();
        timing_recorder_.finish(jobs_scheduler, last_tick_timing_);
    }
}

}
