#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "strata/jobs/thread_pool.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/scene.h"
#include "strata/studio/scene_hooks.h"

namespace strata::studio {

inline constexpr std::size_t monitor_history_capacity = 96;
inline constexpr std::size_t monitor_ledger_capacity = 512;

struct ShadowSpec {
    const sim::SceneDefinition* scene = nullptr;
    std::uint64_t seed = 0;
    std::uint32_t entity_count = 0;
    std::vector<double> parameters;
    sim::SnapshotSettings snapshots;
};

struct MonitorEntry {
    std::uint64_t tick = 0;
    std::uint64_t live = 0;
    std::uint64_t shadow = 0;

    bool match() const noexcept { return live == shadow; }
};

class DeterminismMonitor {
public:
    void enable(std::uint32_t shadow_threads);
    void disable();
    void reset();

    bool enabled() const noexcept { return enabled_; }
    std::uint32_t threads() const noexcept { return threads_; }
    bool has_shadow() const noexcept { return state_.simulation != nullptr; }
    std::uint64_t shadow_tick() const noexcept { return state_.tick; }
    std::optional<std::uint64_t> shadow_hash() const noexcept;

    void ensure_shadow(const ShadowSpec& spec);
    void step(const sim::InputFrame& applied);
    void record_comparison(std::uint64_t live_hash);
    bool rewind(std::uint64_t tick);

    const std::vector<MonitorEntry>& entries() const noexcept { return entries_; }
    const std::optional<MonitorEntry>& first_divergence() const noexcept { return first_divergence_; }
    std::uint64_t compared_ticks() const noexcept { return compared_base_ + ledger_.size(); }
    std::uint64_t matching_ticks() const noexcept { return matching_base_ + matching_in_ledger_; }
    const ecs::SnapshotRing* shadow_ring() const noexcept;
    sim::SceneState& shadow_state() noexcept { return state_; }

private:
    struct LedgerEntry {
        std::uint64_t tick = 0;
        bool matched = false;
    };

    void discard_shadow();
    void append_to_ledger(const MonitorEntry& entry);
    void forget_comparisons_after(std::uint64_t tick);

    bool enabled_ = false;
    std::uint32_t threads_ = 1;
    std::unique_ptr<jobs::ThreadPool> pool_;
    sim::SceneState state_;
    const sim::SceneDefinition* scene_ = nullptr;
    std::vector<MonitorEntry> entries_;
    std::optional<MonitorEntry> first_divergence_;
    std::vector<LedgerEntry> ledger_;
    std::uint64_t compared_base_ = 0;
    std::uint64_t matching_base_ = 0;
    std::uint64_t base_last_tick_ = 0;
    std::uint64_t matching_in_ledger_ = 0;
};

MonitorReadout monitor_readout(const DeterminismMonitor& monitor, const sim::SceneState& live);

}
