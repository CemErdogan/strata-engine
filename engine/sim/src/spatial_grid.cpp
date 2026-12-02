#include "strata/sim/spatial_grid.h"

#include <algorithm>

#include "strata/core/assertion.h"
#include "strata/jobs/parallel_for.h"

namespace strata::sim {

SpatialGridConfig fit_grid_config(core::Vec2 origin, core::Vec2 extent, float cell_size) {
    STRATA_ASSERT(cell_size > 0.0F);
    SpatialGridConfig config;
    config.origin = origin;
    config.cell_size = cell_size;
    config.columns = static_cast<std::uint32_t>(core::math::floor(extent.x / cell_size)) + 1U;
    config.rows = static_cast<std::uint32_t>(core::math::floor(extent.y / cell_size)) + 1U;
    return config;
}

std::uint32_t grid_range_count_for(std::size_t item_count) noexcept {
    const std::size_t ranges = (item_count + grid_items_per_range - 1) / grid_items_per_range;
    return static_cast<std::uint32_t>(std::clamp<std::size_t>(ranges, 1, grid_max_range_count));
}

SpatialGrid::SpatialGrid(const SpatialGridConfig& config) : config_(config) {
    STRATA_ASSERT(config.cell_size > 0.0F);
    STRATA_ASSERT(config.columns > 0 && config.rows > 0);
    STRATA_ASSERT(static_cast<std::uint64_t>(config.columns) * config.rows < 0xffffffffULL);
    cell_start_.assign(static_cast<std::size_t>(cell_count()) + 1, 0);
    cell_totals_.assign(cell_count(), 0);
}

std::uint32_t SpatialGrid::cell_index_of(core::Vec2 position) const noexcept {
    const std::uint32_t column = clamp_cell((position.x - config_.origin.x) / config_.cell_size, config_.columns);
    const std::uint32_t row = clamp_cell((position.y - config_.origin.y) / config_.cell_size, config_.rows);
    return row * config_.columns + column;
}

std::size_t SpatialGrid::range_begin(std::uint32_t range) const noexcept {
    return static_cast<std::size_t>(static_cast<std::uint64_t>(positions_.size()) * range / range_count_);
}

void SpatialGrid::prepare(std::span<const core::Vec2> positions, std::uint32_t range_count) {
    STRATA_ASSERT(range_count >= 1);
    STRATA_ASSERT(positions.size() < 0xffffffffULL);
    positions_ = positions;
    range_count_ = range_count;
    const std::size_t cells = cell_count();
    cell_of_.resize(positions.size());
    range_counts_.assign(cells * range_count, 0);
    range_cursors_.resize(cells * range_count);
    slot_items_.resize(positions.size());
    slot_positions_.resize(positions.size());
}

void SpatialGrid::count(std::uint32_t range) {
    STRATA_ASSERT(range < range_count_);
    std::uint32_t* histogram = range_counts_.data() + static_cast<std::size_t>(range) * cell_count();
    const std::size_t end = range_begin(range + 1);
    for (std::size_t item = range_begin(range); item < end; ++item) {
        const std::uint32_t cell = cell_index_of(positions_[item]);
        cell_of_[item] = cell;
        ++histogram[cell];
    }
}

void SpatialGrid::prefix_sum() {
    total_cells(0, cell_count());
    scan_cell_totals();
    place_cells(0, cell_count());
}

void SpatialGrid::total_cells(std::uint32_t first_cell, std::uint32_t end_cell) {
    const std::size_t cells = cell_count();
    for (std::uint32_t cell = first_cell; cell < end_cell; ++cell) {
        std::uint32_t total = 0;
        for (std::uint32_t range = 0; range < range_count_; ++range) {
            total += range_counts_[static_cast<std::size_t>(range) * cells + cell];
        }
        cell_totals_[cell] = total;
    }
}

void SpatialGrid::scan_cell_totals() {
    const std::size_t cells = cell_count();
    std::uint32_t running = 0;
    for (std::size_t cell = 0; cell < cells; ++cell) {
        cell_start_[cell] = running;
        running += cell_totals_[cell];
    }
    cell_start_[cells] = running;
}

void SpatialGrid::place_cells(std::uint32_t first_cell, std::uint32_t end_cell) {
    const std::size_t cells = cell_count();
    for (std::uint32_t cell = first_cell; cell < end_cell; ++cell) {
        std::uint32_t running = cell_start_[cell];
        for (std::uint32_t range = 0; range < range_count_; ++range) {
            const std::size_t index = static_cast<std::size_t>(range) * cells + cell;
            range_cursors_[index] = running;
            running += range_counts_[index];
        }
    }
}

void SpatialGrid::scatter(std::uint32_t range) {
    STRATA_ASSERT(range < range_count_);
    std::uint32_t* cursors = range_cursors_.data() + static_cast<std::size_t>(range) * cell_count();
    const std::size_t end = range_begin(range + 1);
    for (std::size_t item = range_begin(range); item < end; ++item) {
        const std::uint32_t slot = cursors[cell_of_[item]]++;
        slot_items_[slot] = static_cast<std::uint32_t>(item);
        slot_positions_[slot] = positions_[item];
    }
}

void SpatialGrid::build(std::span<const core::Vec2> positions, std::uint32_t range_count) {
    prepare(positions, range_count);
    for (std::uint32_t range = 0; range < range_count_; ++range) {
        count(range);
    }
    prefix_sum();
    for (std::uint32_t range = 0; range < range_count_; ++range) {
        scatter(range);
    }
}

void SpatialGrid::build_parallel(std::span<const core::Vec2> positions, std::uint32_t range_count,
                                 jobs::TaskContext task, jobs::JobLabel label) {
    prepare(positions, range_count);
    const jobs::IndexRange ranges{0, range_count_};
    const jobs::IndexRange cells{0, cell_count()};
    jobs::parallel_for(
        task, ranges, 1,
        [this](jobs::IndexRange leaf, std::uint32_t) {
            for (std::size_t range = leaf.begin; range < leaf.end; ++range) {
                count(static_cast<std::uint32_t>(range));
            }
        },
        label);
    jobs::parallel_for(
        task, cells, grid_cells_per_leaf,
        [this](jobs::IndexRange leaf, std::uint32_t) {
            total_cells(static_cast<std::uint32_t>(leaf.begin), static_cast<std::uint32_t>(leaf.end));
        },
        label);
    scan_cell_totals();
    jobs::parallel_for(
        task, cells, grid_cells_per_leaf,
        [this](jobs::IndexRange leaf, std::uint32_t) {
            place_cells(static_cast<std::uint32_t>(leaf.begin), static_cast<std::uint32_t>(leaf.end));
        },
        label);
    jobs::parallel_for(
        task, ranges, 1,
        [this](jobs::IndexRange leaf, std::uint32_t) {
            for (std::size_t range = leaf.begin; range < leaf.end; ++range) {
                scatter(static_cast<std::uint32_t>(range));
            }
        },
        label);
}

void SpatialGrid::query_radius(core::Vec2 center, float radius, std::vector<std::uint32_t>& out) const {
    out.clear();
    visit_radius(center, radius, [&out](std::uint32_t item, core::Vec2) { out.push_back(item); });
}

}
