#pragma once

#include <cstdint>

#include "strata/ecs/chunk_view.h"
#include "strata/ecs/command_buffer.h"
#include "strata/ecs/command_key.h"
#include "strata/ecs/component.h"
#include "strata/ecs/system_access.h"
#include "strata/ecs/system_context.h"
#include "strata/ecs/world.h"

namespace strata::ecs {

template <DataComponent T>
class Res {
public:
    explicit Res(const World& world) noexcept : id_(world.resource_id<T>()) {}

    void declare(SystemAccess& access) const noexcept { access.resource_reads.set(id_); }
    void prepare(SystemContext& context) noexcept { value_ = context.world().resource<T>(); }

    const T& operator*() const noexcept { return *value_; }
    const T* operator->() const noexcept { return value_; }

private:
    ResourceId id_;
    const T* value_ = nullptr;
};

template <DataComponent T>
class ResMut {
public:
    explicit ResMut(const World& world) noexcept : id_(world.resource_id<T>()) {}

    void declare(SystemAccess& access) const noexcept { access.resource_writes.set(id_); }
    void prepare(SystemContext& context) noexcept { value_ = context.world_for_declared_writes().resource_mut<T>(); }

    T& operator*() const noexcept { return *value_; }
    T* operator->() const noexcept { return value_; }

private:
    ResourceId id_;
    T* value_ = nullptr;
};

class Commands {
public:
    explicit Commands(const World&) noexcept {}

    void declare(SystemAccess& access) const noexcept { access.records_commands = true; }
    void prepare(SystemContext& context) noexcept {
        context_ = &context;
        system_ = context.system_index();
    }

    template <typename... Terms>
    CommandBuffer::Recorder at(const ChunkView<Terms...>& view, std::uint32_t row) noexcept {
        return context_->command_buffer_for_worker(view.worker_index()).at(view.command_key(system_, row));
    }

    CommandBuffer::Recorder outside_iteration() noexcept {
        return context_->command_buffer().at(CommandKey{system_});
    }

private:
    SystemContext* context_ = nullptr;
    std::uint32_t system_ = 0;
};

}
