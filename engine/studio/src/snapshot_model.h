#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "strata/ecs/snapshot_ring.h"

namespace strata::studio {

struct SnapshotRow {
    std::uint32_t age = 0;
    ecs::SnapshotSlotStats stats;
};

struct SnapshotView {
    bool enabled = false;
    ecs::SnapshotMode mode = ecs::SnapshotMode::dirty;
    std::uint32_t capacity = 0;
    std::uint32_t occupancy = 0;
    std::vector<SnapshotRow> rows;
    std::uint64_t copied_columns = 0;
    std::uint64_t referenced_columns = 0;
    std::uint64_t copied_bytes = 0;
    std::uint64_t referenced_bytes = 0;
    std::size_t largest_slot_bytes = 0;
    double mean_dirty_ratio = 0.0;
    double newest_dirty_ratio = 0.0;
    ecs::SnapshotPoolStats pool;
};

SnapshotView build_snapshot_view(const ecs::SnapshotRing* ring);

}
