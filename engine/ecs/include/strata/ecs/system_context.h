#pragma once

#include <cstdint>
#include <span>

#include "strata/core/assertion.h"
#include "strata/core/pcg32.h"
#include "strata/ecs/command_buffer.h"
#include "strata/ecs/component.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/world.h"
#include "strata/jobs/job_label.h"
#include "strata/jobs/task_context.h"

namespace strata::ecs {

template <typename... Terms>
class Query;

template <DataComponent T>
class ResMut;

class SystemContext {
public:
    SystemContext(World& world, std::uint32_t system_index, std::uint64_t last_run_version,
                  std::uint64_t run_version, std::span<CommandBuffer> buffers, jobs::TaskContext task) noexcept
        : world_(&world), system_index_(system_index), last_run_version_(last_run_version),
          run_version_(run_version), buffers_(buffers), task_(task) {}

    SystemContext(const SystemContext&) = delete;
    SystemContext& operator=(const SystemContext&) = delete;

    const World& world() const noexcept { return *world_; }
    std::uint32_t system_index() const noexcept { return system_index_; }
    std::uint64_t last_run_version() const noexcept { return last_run_version_; }
    std::uint64_t run_version() const noexcept { return run_version_; }
    std::uint64_t tick() const noexcept { return world_->tick(); }

    jobs::TaskContext task_context() const noexcept { return task_; }
    std::uint32_t worker_index() const noexcept { return task_.worker_index(); }
    jobs::JobLabel job_label() const noexcept { return jobs::JobLabel{system_index_ + 1}; }

    CommandBuffer& command_buffer() noexcept {
        STRATA_ASSERT_MSG(!inside_parallel_loop_,
                          "commands outside chunk iteration are recorded only from the system body");
        return buffers_[task_.worker_index()];
    }
    CommandBuffer& command_buffer_for_worker(std::uint32_t worker) noexcept { return buffers_[worker]; }

    std::uint32_t begin_loop() noexcept { return next_loop_++; }
    bool inside_parallel_loop() const noexcept { return inside_parallel_loop_; }
    void set_inside_parallel_loop(bool inside) noexcept { inside_parallel_loop_ = inside; }

    core::Pcg32 random(Entity entity) const noexcept { return world_->random_stream(system_index_, entity); }
    core::Pcg32 random(std::uint64_t subject) const noexcept { return world_->random_stream(system_index_, subject); }

private:
    template <typename... Terms>
    friend class Query;

    template <DataComponent T>
    friend class ResMut;

    World& world_for_declared_writes() noexcept { return *world_; }

    World* world_;
    std::uint32_t system_index_;
    std::uint64_t last_run_version_;
    std::uint64_t run_version_;
    std::span<CommandBuffer> buffers_;
    jobs::TaskContext task_;
    std::uint32_t next_loop_ = 0;
    bool inside_parallel_loop_ = false;
};

}
