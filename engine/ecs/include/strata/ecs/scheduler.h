#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "strata/core/move_only_function.h"
#include "strata/ecs/command_buffer.h"
#include "strata/ecs/schedule_layout.h"
#include "strata/ecs/system_access.h"
#include "strata/ecs/system_context.h"
#include "strata/ecs/tick_timing.h"
#include "strata/ecs/world.h"
#include "strata/jobs/task_context.h"
#include "strata/jobs/thread_pool.h"

namespace strata::ecs {

struct SystemInfo {
    std::string name;
    SystemAccess access;
    std::uint64_t last_run_version = 0;
};

class Scheduler {
public:
    Scheduler();
    ~Scheduler();
    Scheduler(Scheduler&&) noexcept;
    Scheduler& operator=(Scheduler&&) noexcept;
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    template <typename... Params, typename Function>
    std::uint32_t add_system([[maybe_unused]] World& world, std::string_view name, Function function) {
        std::tuple<Params...> params{Params(world)...};
        SystemAccess access;
        std::apply([&access](const Params&... each) { (each.declare(access), ...); }, params);
        return add_entry(name, access,
                         core::MoveOnlyFunction<void(SystemContext&)>(
                             [params = std::move(params), function = std::move(function)](
                                 SystemContext& context) mutable {
                                 std::apply(
                                     [&context, &function](Params&... each) {
                                         (each.prepare(context), ...);
                                         function(context, each...);
                                     },
                                     params);
                             }));
    }

    void run(World& world);
    void run(World& world, jobs::ThreadPool& pool);
    void run(World& world, jobs::ThreadPool* pool);
    void run(World& world, jobs::TaskContext task);

    std::size_t system_count() const noexcept { return infos_.size(); }
    const SystemInfo& system(std::size_t index) const noexcept { return infos_[index]; }
    const ScheduleLayout& layout() const noexcept { return layout_; }

    void copy_run_versions(std::vector<std::uint64_t>& out) const;
    void restore_run_versions(std::span<const std::uint64_t> versions) noexcept;

    void set_timing_capture(bool enabled) noexcept { timing_capture_ = enabled; }
    bool timing_capture() const noexcept { return timing_capture_; }
    const TickTiming& last_tick_timing() const noexcept { return last_tick_timing_; }

private:
    std::uint32_t add_entry(std::string_view name, const SystemAccess& access,
                            core::MoveOnlyFunction<void(SystemContext&)> body);
    void ensure_command_buffers(const World& world, std::uint32_t thread_count);
    void run_system(World& world, std::uint32_t index, std::uint64_t base_version, jobs::TaskContext task);
    void run_stage(World& world, const ScheduleStage& stage, std::uint64_t base_version, jobs::TaskContext task);
    void apply_command_buffers(World& world, std::uint32_t thread_count);

    std::vector<SystemInfo> infos_;
    std::vector<core::MoveOnlyFunction<void(SystemContext&)>> bodies_;
    ScheduleLayout layout_;
    std::vector<CommandBuffer> buffers_;
    std::vector<CommandBuffer*> buffer_list_;
    const TypeRegistry* registry_ = nullptr;
    std::unique_ptr<jobs::ThreadPool> inline_pool_;
    bool timing_capture_ = false;
    TickTimingRecorder timing_recorder_;
    TickTiming last_tick_timing_;
};

}
