#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "strata/ecs/reflection.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/snapshot_ring.h"
#include "strata/ecs/world.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/input_frame.h"

namespace strata::sim::physics {
class PhysicsFrame;
}

namespace strata::sim {

class SceneScratch {
public:
    SceneScratch() = default;
    SceneScratch(const SceneScratch&) = delete;
    SceneScratch& operator=(const SceneScratch&) = delete;
    virtual ~SceneScratch() = default;

    virtual const physics::PhysicsFrame* physics_frame() const noexcept { return nullptr; }
};

struct SnapshotSettings {
    std::uint32_t capacity = 0;
    ecs::SnapshotMode mode = ecs::SnapshotMode::dirty;
    bool every_tick = true;
};

struct SceneConfig {
    std::uint64_t seed = 0;
    std::uint32_t threads = 1;
    std::uint32_t entity_count = 0;
    std::vector<double> parameters;
};

class SceneSimulation {
public:
    explicit SceneSimulation(const SceneConfig& config) : config_(config), world_(config.seed) {}

    SceneSimulation(const SceneSimulation&) = delete;
    SceneSimulation& operator=(const SceneSimulation&) = delete;

    void step(jobs::ThreadPool* pool = nullptr);
    void step(const InputFrame& input, jobs::ThreadPool* pool = nullptr);
    std::size_t apply_input(const InputFrame& input);
    std::expected<void, std::string> check_edit_target(const ComponentEdit& edit) const;

    const SceneConfig& config() const noexcept { return config_; }
    ecs::World& world() noexcept { return world_; }
    const ecs::World& world() const noexcept { return world_; }
    ecs::Scheduler& scheduler() noexcept { return scheduler_; }
    const ecs::Scheduler& scheduler() const noexcept { return scheduler_; }
    ecs::ReflectionTable& reflection() noexcept { return reflection_; }
    const ecs::ReflectionTable& reflection() const noexcept { return reflection_; }

    void configure_snapshots(const SnapshotSettings& settings);
    const SnapshotSettings& snapshot_settings() const noexcept { return snapshot_settings_; }
    bool snapshots_enabled() const noexcept { return ring_ != nullptr; }
    const ecs::SnapshotSlotStats* take_snapshot();
    std::optional<ecs::SnapshotRestoreStats> restore_snapshot(std::uint64_t tick);
    const ecs::SnapshotRing* snapshot_ring() const noexcept { return ring_.get(); }
    const InputFrame* applied_input(std::uint64_t tick) const noexcept;

    const SceneScratch* scratch() const noexcept { return scratch_.get(); }

    template <typename T, typename... Arguments>
    T& emplace_scratch(Arguments&&... arguments) {
        auto owned = std::make_unique<T>(static_cast<Arguments&&>(arguments)...);
        T& result = *owned;
        scratch_ = std::move(owned);
        return result;
    }

    template <ecs::Component T>
    void reflect(std::string_view name, std::initializer_list<ecs::FieldInfo> fields) {
        reflection_.add(world_.component_id<T>(), name, std::span<const ecs::FieldInfo>(fields.begin(), fields.size()));
    }

private:
    bool apply_edit(const ComponentEdit& edit);

    SceneConfig config_;
    ecs::World world_;
    ecs::Scheduler scheduler_;
    ecs::ReflectionTable reflection_;
    std::unique_ptr<SceneScratch> scratch_;
    SnapshotSettings snapshot_settings_;
    std::unique_ptr<ecs::SnapshotRing> ring_;
    std::vector<InputFrame> input_history_;
};

}
