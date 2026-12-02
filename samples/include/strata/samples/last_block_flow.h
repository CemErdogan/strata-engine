#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "strata/jobs/job_label.h"
#include "strata/jobs/task_context.h"
#include "strata/samples/last_block_city.h"

namespace strata::samples::block {

inline constexpr std::uint8_t flow_direction_mask = 0x0f;
inline constexpr std::uint8_t cell_flag_mask = 0xf0;
inline constexpr std::uint8_t cell_solid = 0x10;
inline constexpr std::uint8_t cell_wall = 0x20;
inline constexpr std::uint8_t cell_unit = 0x40;
inline constexpr std::uint8_t cell_core = 0x80;
inline constexpr std::uint8_t cell_blocking = cell_solid | cell_wall | cell_unit;
inline constexpr std::uint32_t flow_unreachable = std::numeric_limits<std::uint32_t>::max();
inline constexpr std::uint32_t flow_direction_count = 8;
inline constexpr std::size_t flow_rows_per_leaf = 16;

inline constexpr std::array<std::int8_t, flow_direction_count + 1> flow_step_x = {0, 0, 1, 0, -1, 1, 1, -1, -1};
inline constexpr std::array<std::int8_t, flow_direction_count + 1> flow_step_y = {0, -1, 0, 1, 0, -1, 1, 1, -1};

constexpr bool flow_direction_is_diagonal(std::uint32_t direction) noexcept {
    return direction > 4;
}

struct FlowCosts {
    std::uint32_t straight = 10;
    std::uint32_t diagonal = 14;
    std::uint32_t wall_penalty = 400;
    std::uint32_t unit_penalty = 160;
};

std::uint8_t static_cell_flags(CellKind kind) noexcept;

class FlowField {
public:
    void resize(std::uint32_t columns, std::uint32_t rows);
    void load_static_flags(const CityMap& city);

    std::uint32_t columns() const noexcept { return columns_; }
    std::uint32_t rows() const noexcept { return rows_; }
    std::span<std::uint8_t> flags() noexcept { return flags_; }
    std::span<const std::uint8_t> flags() const noexcept { return flags_; }
    std::span<const std::uint8_t> cells() const noexcept { return cells_; }
    std::span<const std::uint32_t> distances() const noexcept { return distances_; }

    void integrate(const FlowCosts& costs);
    void derive_directions(std::uint32_t first_row, std::uint32_t end_row, const FlowCosts& costs);
    void rebuild(const FlowCosts& costs);
    void rebuild_parallel(const FlowCosts& costs, jobs::TaskContext task, jobs::JobLabel label = {});

private:
    std::size_t index_of(std::uint32_t x, std::uint32_t y) const noexcept {
        return static_cast<std::size_t>(y) * columns_ + x;
    }
    bool step_is_open(std::uint32_t x, std::uint32_t y, std::uint32_t direction, std::uint32_t& next) const noexcept;
    std::uint32_t entry_penalty(std::uint8_t flags, const FlowCosts& costs) const noexcept;
    void relax_neighbours(std::uint32_t cell, std::uint32_t distance, const FlowCosts& costs);

    std::uint32_t columns_ = 0;
    std::uint32_t rows_ = 0;
    std::vector<std::uint8_t> flags_;
    std::vector<std::uint8_t> cells_;
    std::vector<std::uint32_t> distances_;
    std::vector<std::vector<std::uint32_t>> buckets_;
    std::size_t pending_ = 0;
};

}
