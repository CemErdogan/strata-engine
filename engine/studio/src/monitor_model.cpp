#include "monitor_model.h"

#include <algorithm>
#include <utility>

#include "strata/core/assertion.h"
#include "strata/jobs/pool_options.h"
#include "strata/sim/fixed_step_loop.h"

namespace strata::studio {

void DeterminismMonitor::enable(std::uint32_t shadow_threads) {
    const std::uint32_t wanted = std::max<std::uint32_t>(shadow_threads, 1);
    if (enabled_ && wanted == threads_) {
        return;
    }
    enabled_ = true;
    threads_ = wanted;
    reset();
    pool_.reset();
}

void DeterminismMonitor::disable() {
    enabled_ = false;
    reset();
    pool_.reset();
}

void DeterminismMonitor::reset() {
    discard_shadow();
    entries_.clear();
    first_divergence_.reset();
    ledger_.clear();
    compared_base_ = 0;
    matching_base_ = 0;
    base_last_tick_ = 0;
    matching_in_ledger_ = 0;
}

void DeterminismMonitor::discard_shadow() {
    state_ = sim::SceneState{};
    scene_ = nullptr;
}

std::optional<std::uint64_t> DeterminismMonitor::shadow_hash() const noexcept {
    return sim::scene_state_hash(state_);
}

const ecs::SnapshotRing* DeterminismMonitor::shadow_ring() const noexcept {
    return state_.simulation ? state_.simulation->snapshot_ring() : nullptr;
}

void DeterminismMonitor::ensure_shadow(const ShadowSpec& spec) {
    STRATA_ASSERT_MSG(enabled_, "the shadow world exists only while the monitor is enabled");
    STRATA_ASSERT_MSG(spec.scene != nullptr, "a shadow world needs a scene");
    if (state_.simulation) {
        return;
    }
    if (!pool_ || pool_->thread_count() != threads_) {
        jobs::PoolOptions options;
        options.thread_count = threads_;
        options.record_timing = false;
        pool_ = std::make_unique<jobs::ThreadPool>(options);
    }
    scene_ = spec.scene;
    state_ = sim::SceneState{};
    state_.seed = spec.seed;
    state_.threads = threads_;
    state_.pool = pool_.get();
    state_.entity_count = spec.entity_count;
    state_.parameters = spec.parameters;
    state_.snapshots = spec.snapshots;
    sim::ensure_simulation(*scene_, state_);
}

void DeterminismMonitor::step(const sim::InputFrame& applied) {
    STRATA_ASSERT_MSG(state_.simulation != nullptr, "the shadow world must exist before it is stepped");
    state_.pending_input = applied;
    static_cast<void>(sim::step_scene_tick(*scene_, state_));
}

void DeterminismMonitor::record_comparison(std::uint64_t live_hash) {
    STRATA_ASSERT_MSG(state_.simulation != nullptr, "the shadow world must exist before it is compared");
    const MonitorEntry entry{state_.tick, live_hash, *shadow_hash()};
    const bool in_ledger = !ledger_.empty() && ledger_.back().tick == entry.tick;
    const bool in_strip = !entries_.empty() && entries_.back().tick == entry.tick;
    if (in_strip) {
        return;
    }
    if (!in_ledger) {
        append_to_ledger(entry);
    }
    if (!entry.match() && !first_divergence_) {
        first_divergence_ = entry;
    }
    if (entries_.size() == monitor_history_capacity) {
        entries_.erase(entries_.begin());
    }
    entries_.push_back(entry);
}

void DeterminismMonitor::append_to_ledger(const MonitorEntry& entry) {
    if (ledger_.size() == monitor_ledger_capacity) {
        const LedgerEntry& oldest = ledger_.front();
        ++compared_base_;
        if (oldest.matched) {
            ++matching_base_;
            --matching_in_ledger_;
        }
        base_last_tick_ = oldest.tick;
        ledger_.erase(ledger_.begin());
    }
    ledger_.push_back(LedgerEntry{entry.tick, entry.match()});
    if (entry.match()) {
        ++matching_in_ledger_;
    }
}

void DeterminismMonitor::forget_comparisons_after(std::uint64_t tick) {
    while (!entries_.empty() && entries_.back().tick > tick) {
        entries_.pop_back();
    }
    while (!ledger_.empty() && ledger_.back().tick > tick) {
        if (ledger_.back().matched) {
            --matching_in_ledger_;
        }
        ledger_.pop_back();
    }
    if (ledger_.empty() && compared_base_ > 0 && base_last_tick_ > tick) {
        compared_base_ = 0;
        matching_base_ = 0;
        base_last_tick_ = 0;
    }
    if (first_divergence_ && first_divergence_->tick > tick) {
        first_divergence_.reset();
    }
}

bool DeterminismMonitor::rewind(std::uint64_t tick) {
    if (!state_.simulation) {
        return true;
    }
    if (tick >= state_.tick) {
        return true;
    }
    if (sim::restore_scene_to_tick(state_, tick)) {
        forget_comparisons_after(tick);
        return true;
    }
    discard_shadow();
    forget_comparisons_after(tick);
    return false;
}

MonitorReadout monitor_readout(const DeterminismMonitor& monitor, const sim::SceneState& live) {
    MonitorReadout readout;
    if (!monitor.enabled()) {
        return readout;
    }
    readout.shadow_threads = monitor.threads();
    readout.shadow_tick = monitor.shadow_tick();
    readout.compared_ticks = monitor.compared_ticks();
    readout.matching_ticks = monitor.matching_ticks();
    if (!monitor.has_shadow() || monitor.entries().empty()) {
        readout.state = MonitorState::waiting;
        return readout;
    }
    const MonitorEntry& latest = monitor.entries().back();
    readout.has_hashes = true;
    readout.live_hash = latest.live;
    readout.shadow_hash = latest.shadow;
    if (const auto& first = monitor.first_divergence()) {
        readout.state = MonitorState::diverged;
        readout.first_diverging_tick = first->tick;
    } else if (monitor.shadow_tick() != live.tick) {
        readout.state = MonitorState::catching_up;
    } else {
        readout.state = MonitorState::in_sync;
    }
    return readout;
}

}
