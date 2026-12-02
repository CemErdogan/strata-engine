#include <algorithm>
#include <cstdint>

#include "strata/jobs/index_range.h"
#include "strata/jobs/parallel_for.h"
#include "strata/samples/last_block_flow.h"

namespace strata::samples::block {

std::uint8_t static_cell_flags(CellKind kind) noexcept {
    switch (kind) {
    case CellKind::building:
    case CellKind::border:
        return cell_solid;
    case CellKind::core:
        return cell_core;
    case CellKind::road:
    case CellKind::plaza:
    case CellKind::gate:
        return 0;
    }
    return cell_solid;
}

void FlowField::resize(std::uint32_t columns, std::uint32_t rows) {
    columns_ = columns;
    rows_ = rows;
    const std::size_t count = static_cast<std::size_t>(columns) * rows;
    flags_.assign(count, cell_solid);
    cells_.assign(count, cell_solid);
    distances_.assign(count, flow_unreachable);
}

void FlowField::load_static_flags(const CityMap& city) {
    resize(city.columns, city.rows);
    for (std::size_t cell = 0; cell < flags_.size(); ++cell) {
        flags_[cell] = static_cell_flags(static_cast<CellKind>(city.cells[cell]));
    }
}

bool FlowField::step_is_open(std::uint32_t x, std::uint32_t y, std::uint32_t direction,
                             std::uint32_t& next) const noexcept {
    const std::int64_t next_x = static_cast<std::int64_t>(x) + flow_step_x[direction];
    const std::int64_t next_y = static_cast<std::int64_t>(y) + flow_step_y[direction];
    if (next_x < 0 || next_y < 0 || next_x >= static_cast<std::int64_t>(columns_) ||
        next_y >= static_cast<std::int64_t>(rows_)) {
        return false;
    }
    next = static_cast<std::uint32_t>(index_of(static_cast<std::uint32_t>(next_x), static_cast<std::uint32_t>(next_y)));
    if ((flags_[next] & cell_solid) != 0) {
        return false;
    }
    if (!flow_direction_is_diagonal(direction)) {
        return true;
    }
    const std::uint8_t beside_x = flags_[index_of(static_cast<std::uint32_t>(next_x), y)];
    const std::uint8_t beside_y = flags_[index_of(x, static_cast<std::uint32_t>(next_y))];
    return ((beside_x | beside_y) & cell_blocking) == 0;
}

std::uint32_t FlowField::entry_penalty(std::uint8_t flags, const FlowCosts& costs) const noexcept {
    std::uint32_t penalty = 0;
    if ((flags & cell_wall) != 0) {
        penalty += costs.wall_penalty;
    }
    if ((flags & cell_unit) != 0) {
        penalty += costs.unit_penalty;
    }
    return penalty;
}

void FlowField::relax_neighbours(std::uint32_t cell, std::uint32_t distance, const FlowCosts& costs) {
    const std::uint32_t x = cell % columns_;
    const std::uint32_t y = cell / columns_;
    const std::uint32_t leaving = entry_penalty(flags_[cell], costs);
    for (std::uint32_t direction = 1; direction <= flow_direction_count; ++direction) {
        std::uint32_t next = 0;
        if (!step_is_open(x, y, direction, next) || (flags_[next] & cell_core) != 0) {
            continue;
        }
        const std::uint32_t step = flow_direction_is_diagonal(direction) ? costs.diagonal : costs.straight;
        const std::uint32_t candidate = distance + step + leaving;
        if (candidate < distances_[next]) {
            distances_[next] = candidate;
            buckets_[candidate % buckets_.size()].push_back(next);
            ++pending_;
        }
    }
}

void FlowField::integrate(const FlowCosts& costs) {
    const std::size_t bucket_count =
        static_cast<std::size_t>(costs.diagonal) + costs.wall_penalty + costs.unit_penalty + 1;
    if (buckets_.size() != bucket_count) {
        buckets_.assign(bucket_count, std::vector<std::uint32_t>{});
    }
    for (std::vector<std::uint32_t>& bucket : buckets_) {
        bucket.clear();
    }
    std::fill(distances_.begin(), distances_.end(), flow_unreachable);
    pending_ = 0;
    for (std::uint32_t cell = 0; cell < flags_.size(); ++cell) {
        if ((flags_[cell] & cell_core) != 0) {
            distances_[cell] = 0;
            buckets_[0].push_back(cell);
            ++pending_;
        }
    }
    for (std::uint32_t current = 0; pending_ > 0; ++current) {
        std::vector<std::uint32_t>& bucket = buckets_[current % bucket_count];
        for (std::size_t entry = 0; entry < bucket.size(); ++entry) {
            const std::uint32_t cell = bucket[entry];
            --pending_;
            if (distances_[cell] == current) {
                relax_neighbours(cell, current, costs);
            }
        }
        bucket.clear();
    }
}

void FlowField::derive_directions(std::uint32_t first_row, std::uint32_t end_row, const FlowCosts& costs) {
    for (std::uint32_t y = first_row; y < end_row; ++y) {
        for (std::uint32_t x = 0; x < columns_; ++x) {
            const std::size_t cell = index_of(x, y);
            const std::uint8_t flags = flags_[cell] & cell_flag_mask;
            std::uint32_t best = flow_unreachable;
            std::uint32_t chosen = 0;
            if ((flags & (cell_solid | cell_core)) == 0) {
                for (std::uint32_t direction = 1; direction <= flow_direction_count; ++direction) {
                    std::uint32_t next = 0;
                    if (!step_is_open(x, y, direction, next) || distances_[next] == flow_unreachable) {
                        continue;
                    }
                    const std::uint32_t step =
                        flow_direction_is_diagonal(direction) ? costs.diagonal : costs.straight;
                    const std::uint32_t candidate = distances_[next] + step + entry_penalty(flags_[next], costs);
                    if (candidate < best) {
                        best = candidate;
                        chosen = direction;
                    }
                }
            }
            cells_[cell] = static_cast<std::uint8_t>(flags | chosen);
        }
    }
}

void FlowField::rebuild(const FlowCosts& costs) {
    integrate(costs);
    derive_directions(0, rows_, costs);
}

void FlowField::rebuild_parallel(const FlowCosts& costs, jobs::TaskContext task, jobs::JobLabel label) {
    integrate(costs);
    jobs::parallel_for(
        task, jobs::IndexRange{0, rows_}, flow_rows_per_leaf,
        [this, &costs](jobs::IndexRange leaf, std::uint32_t) {
            derive_directions(static_cast<std::uint32_t>(leaf.begin), static_cast<std::uint32_t>(leaf.end), costs);
        },
        label);
}

}
