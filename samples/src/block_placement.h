#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

#include "strata/samples/last_block.h"
#include "strata/samples/last_block_city.h"
#include "strata/samples/last_block_flow.h"

namespace strata::samples::block {

struct CellGrid {
    std::span<const std::uint8_t> cells;
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;

    bool contains(std::int64_t x, std::int64_t y) const noexcept {
        return x >= 0 && y >= 0 && x < static_cast<std::int64_t>(columns) && y < static_cast<std::int64_t>(rows);
    }

    std::uint8_t cell(std::uint32_t x, std::uint32_t y) const noexcept {
        return cells[static_cast<std::size_t>(y) * columns + x];
    }
};

struct WallSpan {
    bool valid = false;
    bool occupied = false;
    CellRect cells;
};

template <typename Tiles>
bool can_carry_wall(const Tiles& tiles, const CityMap& city, std::int64_t x, std::int64_t y) noexcept {
    return tiles.contains(x, y) &&
           city.at(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)) == CellKind::road;
}

template <typename Tiles>
bool is_solid_cell(const Tiles& tiles, std::int64_t x, std::int64_t y) noexcept {
    return tiles.contains(x, y) &&
           (tiles.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)) & cell_solid) != 0;
}

template <typename Tiles>
WallSpan wall_span_along(const Tiles& tiles, const CityMap& city, std::uint32_t x, std::uint32_t y,
                         bool horizontal) noexcept {
    const std::int64_t step_x = horizontal ? 1 : 0;
    const std::int64_t step_y = horizontal ? 0 : 1;
    std::int64_t low_x = x;
    std::int64_t low_y = y;
    std::int64_t high_x = x;
    std::int64_t high_y = y;
    std::uint32_t length = 1;
    while (!is_solid_cell(tiles, low_x - step_x, low_y - step_y)) {
        if (!can_carry_wall(tiles, city, low_x - step_x, low_y - step_y) || ++length > maximum_wall_span) {
            return {};
        }
        low_x -= step_x;
        low_y -= step_y;
    }
    while (!is_solid_cell(tiles, high_x + step_x, high_y + step_y)) {
        if (!can_carry_wall(tiles, city, high_x + step_x, high_y + step_y) || ++length > maximum_wall_span) {
            return {};
        }
        high_x += step_x;
        high_y += step_y;
    }
    WallSpan span;
    span.valid = true;
    span.cells = CellRect{static_cast<std::uint32_t>(low_x), static_cast<std::uint32_t>(low_y),
                          static_cast<std::uint32_t>(high_x - low_x + 1),
                          static_cast<std::uint32_t>(high_y - low_y + 1)};
    for (std::uint32_t cell_y = span.cells.y; cell_y < span.cells.y + span.cells.height; ++cell_y) {
        for (std::uint32_t cell_x = span.cells.x; cell_x < span.cells.x + span.cells.width; ++cell_x) {
            span.occupied = span.occupied || (tiles.cell(cell_x, cell_y) & (cell_wall | cell_unit)) != 0;
        }
    }
    return span;
}

template <typename Tiles>
WallSpan choose_wall_span(const Tiles& tiles, const CityMap& city, std::uint32_t x, std::uint32_t y) noexcept {
    if (!can_carry_wall(tiles, city, x, y)) {
        return {};
    }
    const WallSpan across = wall_span_along(tiles, city, x, y, true);
    const WallSpan down = wall_span_along(tiles, city, x, y, false);
    if (!down.valid) {
        return across;
    }
    if (!across.valid) {
        return down;
    }
    return down.cells.height < across.cells.width ? down : across;
}

enum class SiteKind : std::uint8_t { invalid, taken, road, roof };

template <typename Tiles>
SiteKind unit_site_kind(const Tiles& tiles, const CityMap& city, std::uint32_t x, std::uint32_t y) noexcept {
    if (!tiles.contains(x, y)) {
        return SiteKind::invalid;
    }
    const std::uint8_t flags = tiles.cell(x, y);
    const CellKind kind = city.at(x, y);
    if (kind == CellKind::building && (flags & cell_solid) != 0) {
        return (flags & cell_unit) != 0 ? SiteKind::taken : SiteKind::roof;
    }
    if (kind == CellKind::road || kind == CellKind::plaza || kind == CellKind::building) {
        return (flags & (cell_unit | cell_wall)) != 0 ? SiteKind::taken : SiteKind::road;
    }
    return SiteKind::invalid;
}

inline CellRect spawn_yard_around(const CityMap& city, std::uint32_t x, std::uint32_t y) noexcept {
    const std::uint32_t low_x = x > spawn_area_reach ? x - spawn_area_reach : 1;
    const std::uint32_t low_y = y > spawn_area_reach ? y - spawn_area_reach : 1;
    const std::uint32_t high_x = std::min(x + spawn_area_reach, city.columns - 2);
    const std::uint32_t high_y = std::min(y + spawn_area_reach, city.rows - 2);
    return CellRect{std::max(low_x, 1U), std::max(low_y, 1U), high_x - std::max(low_x, 1U) + 1,
                    high_y - std::max(low_y, 1U) + 1};
}

template <typename Tiles>
bool yard_can_be_cleared(const Tiles& tiles, const CityMap& city, const CellRect& yard) noexcept {
    for (std::uint32_t y = yard.y; y < yard.y + yard.height; ++y) {
        for (std::uint32_t x = yard.x; x < yard.x + yard.width; ++x) {
            const CellKind kind = city.at(x, y);
            if ((tiles.cell(x, y) & (cell_wall | cell_unit | cell_core)) != 0 || kind == CellKind::gate ||
                kind == CellKind::border || kind == CellKind::core) {
                return false;
            }
        }
    }
    return true;
}

constexpr bool lies_in_the_field(const CityMap& city, const CellRect& area) noexcept {
    return area.x + area.width <= city.rampart.x;
}

constexpr bool rects_overlap(const CellRect& a, const CellRect& b) noexcept {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

constexpr bool rect_holds(const CellRect& rect, std::uint32_t x, std::uint32_t y) noexcept {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width && y < rect.y + rect.height;
}

constexpr bool near_the_core(const CityMap& city, std::uint32_t x, std::uint32_t y) noexcept {
    const std::uint32_t gap_x = x < city.core.x ? city.core.x - x
                                                : (x >= city.core.x + city.core.width ? x - (city.core.x + city.core.width - 1) : 0);
    const std::uint32_t gap_y = y < city.core.y ? city.core.y - y
                                                : (y >= city.core.y + city.core.height ? y - (city.core.y + city.core.height - 1) : 0);
    return (gap_x > gap_y ? gap_x : gap_y) < spawn_core_distance;
}

constexpr CommandResult site_failure(SiteKind site) noexcept {
    return site == SiteKind::taken ? CommandResult::occupied : CommandResult::outside;
}

}
