#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "strata/core/math_functions.h"
#include "strata/core/vec2.h"
#include "strata/jobs/job_label.h"
#include "strata/jobs/task_context.h"

namespace strata::sim {

struct SpatialGridConfig {
    core::Vec2 origin;
    float cell_size = 1.0F;
    std::uint32_t columns = 1;
    std::uint32_t rows = 1;
};

SpatialGridConfig fit_grid_config(core::Vec2 origin, core::Vec2 extent, float cell_size);

inline constexpr std::uint32_t grid_items_per_range = 8192;
inline constexpr std::uint32_t grid_max_range_count = 16;
inline constexpr std::uint32_t grid_cells_per_leaf = 4096;

std::uint32_t grid_range_count_for(std::size_t item_count) noexcept;

class SpatialGrid {
public:
    explicit SpatialGrid(const SpatialGridConfig& config);

    void build(std::span<const core::Vec2> positions, std::uint32_t range_count = 1);
    void build_parallel(std::span<const core::Vec2> positions, std::uint32_t range_count, jobs::TaskContext task,
                        jobs::JobLabel label = {});

    void prepare(std::span<const core::Vec2> positions, std::uint32_t range_count);
    void count(std::uint32_t range);
    void prefix_sum();
    void total_cells(std::uint32_t first_cell, std::uint32_t end_cell);
    void scan_cell_totals();
    void place_cells(std::uint32_t first_cell, std::uint32_t end_cell);
    void scatter(std::uint32_t range);

    const SpatialGridConfig& config() const noexcept { return config_; }
    std::uint32_t cell_count() const noexcept { return config_.columns * config_.rows; }
    std::uint32_t item_count() const noexcept { return static_cast<std::uint32_t>(cell_of_.size()); }
    std::uint32_t range_count() const noexcept { return range_count_; }
    std::uint32_t cell_of(std::uint32_t item) const noexcept { return cell_of_[item]; }
    std::span<const std::uint32_t> cell_items(std::uint32_t cell) const noexcept {
        return {slot_items_.data() + cell_start_[cell], cell_start_[cell + 1] - cell_start_[cell]};
    }
    std::span<const std::uint32_t> sorted_items() const noexcept { return slot_items_; }

    std::uint32_t cell_index_of(core::Vec2 position) const noexcept;

    template <typename Visitor>
    void visit_radius(core::Vec2 center, float radius, Visitor&& visitor) const {
        const float radius_squared = radius * radius;
        const float margin_x = rounding_margin(center.x, radius);
        const float margin_y = rounding_margin(center.y, radius);
        const std::uint32_t first_column =
            clamp_cell((center.x - radius - margin_x - config_.origin.x) / config_.cell_size, config_.columns);
        const std::uint32_t last_column =
            clamp_cell((center.x + radius + margin_x - config_.origin.x) / config_.cell_size, config_.columns);
        const std::uint32_t first_row =
            clamp_cell((center.y - radius - margin_y - config_.origin.y) / config_.cell_size, config_.rows);
        const std::uint32_t last_row =
            clamp_cell((center.y + radius + margin_y - config_.origin.y) / config_.cell_size, config_.rows);
        for (std::uint32_t row = first_row; row <= last_row; ++row) {
            for (std::uint32_t column = first_column; column <= last_column; ++column) {
                const std::uint32_t cell = row * config_.columns + column;
                for (std::uint32_t slot = cell_start_[cell]; slot < cell_start_[cell + 1]; ++slot) {
                    const core::Vec2 position = slot_positions_[slot];
                    const float dx = position.x - center.x;
                    const float dy = position.y - center.y;
                    if (dx * dx + dy * dy <= radius_squared) {
                        visitor(slot_items_[slot], position);
                    }
                }
            }
        }
    }

    void query_radius(core::Vec2 center, float radius, std::vector<std::uint32_t>& out) const;

private:
    static float rounding_margin(float center, float radius) noexcept {
        const float magnitude = center < 0.0F ? -center : center;
        return (magnitude + radius) * 1.0e-6F;
    }

    static std::uint32_t clamp_cell(float cell_coordinate, std::uint32_t count) noexcept {
        const float cell = core::math::floor(cell_coordinate);
        if (!(cell > 0.0F)) {
            return 0;
        }
        if (cell >= static_cast<float>(count - 1)) {
            return count - 1;
        }
        return static_cast<std::uint32_t>(cell);
    }

    std::size_t range_begin(std::uint32_t range) const noexcept;

    SpatialGridConfig config_;
    std::uint32_t range_count_ = 1;
    std::span<const core::Vec2> positions_;
    std::vector<std::uint32_t> cell_of_;
    std::vector<std::uint32_t> range_counts_;
    std::vector<std::uint32_t> range_cursors_;
    std::vector<std::uint32_t> cell_totals_;
    std::vector<std::uint32_t> cell_start_;
    std::vector<std::uint32_t> slot_items_;
    std::vector<core::Vec2> slot_positions_;
};

}
