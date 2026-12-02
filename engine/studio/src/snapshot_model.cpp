#include "snapshot_model.h"

#include <algorithm>

namespace strata::studio {

SnapshotView build_snapshot_view(const ecs::SnapshotRing* ring) {
    SnapshotView view;
    if (ring == nullptr) {
        return view;
    }
    view.enabled = true;
    view.mode = ring->mode();
    view.capacity = ring->capacity();
    view.occupancy = ring->occupancy();
    view.pool = ring->pool_stats();
    double ratio_sum = 0.0;
    for (std::uint32_t age = 0; age < view.occupancy; ++age) {
        const ecs::SnapshotSlotStats& stats = ring->slot_stats(age);
        view.rows.push_back(SnapshotRow{age, stats});
        view.copied_columns += stats.copied_columns;
        view.referenced_columns += stats.referenced_columns;
        view.copied_bytes += stats.copied_bytes();
        view.referenced_bytes += stats.referenced_bytes();
        view.largest_slot_bytes = std::max(view.largest_slot_bytes, stats.slot_bytes());
        ratio_sum += stats.dirty_chunk_ratio();
    }
    if (!view.rows.empty()) {
        view.mean_dirty_ratio = ratio_sum / static_cast<double>(view.rows.size());
        view.newest_dirty_ratio = view.rows.back().stats.dirty_chunk_ratio();
    }
    return view;
}

}
