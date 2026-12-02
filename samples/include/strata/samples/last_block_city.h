#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace strata::samples::block {

inline constexpr float cell_size = 4.0F;
inline constexpr std::uint32_t avenue_width = 4;
inline constexpr std::uint32_t street_width = 2;
inline constexpr std::uint32_t alley_width = 1;
inline constexpr std::uint32_t plaza_half = 5;
inline constexpr std::uint32_t core_half = 1;
inline constexpr std::uint32_t minimum_gates = 3;
inline constexpr std::uint32_t maximum_gates = 6;
inline constexpr std::uint32_t minimum_entrances = 1;
inline constexpr std::uint32_t maximum_entrances = 3;
inline constexpr std::uint32_t field_percent = 55;
inline constexpr std::uint32_t rampart_thickness = 2;
inline constexpr std::uint32_t entrance_width = avenue_width;
inline constexpr std::uint32_t plaza_margin = 2;
inline constexpr std::uint32_t minimum_map_cells = 64;
inline constexpr std::uint32_t maximum_map_cells = 1024;

enum class CellKind : std::uint8_t { building, border, road, plaza, core, gate };

constexpr bool is_walkable(CellKind kind) noexcept {
    return kind == CellKind::road || kind == CellKind::plaza || kind == CellKind::gate;
}

struct CityParameters {
    std::uint32_t map_cells = 192;
    std::uint32_t block_min = 6;
    std::uint32_t block_max = 14;
    std::uint32_t gate_count = 4;
    std::uint32_t entrance_count = 1;

    friend constexpr bool operator==(const CityParameters&, const CityParameters&) = default;
};

struct CellRect {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend constexpr bool operator==(const CellRect&, const CellRect&) = default;
};

enum class MapSide : std::uint8_t { north, east, south, west };

inline constexpr std::uint32_t gate_yard_depth = 5;
inline constexpr std::uint32_t arc_wall_gap = 3;

struct GateInfo {
    CellRect cells;
    MapSide side = MapSide::west;
    CellRect yard;
    std::vector<CellRect> runs;
    std::uint32_t cell_count = 0;

    friend bool operator==(const GateInfo&, const GateInfo&) = default;
};

struct CityMap {
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;
    std::vector<std::uint8_t> cells;
    std::vector<CellRect> buildings;
    std::vector<GateInfo> gates;
    CellRect core;
    CellRect plaza;
    CellRect rampart;
    std::vector<CellRect> entrances;
    std::uint32_t arc_inner = 0;
    std::uint32_t arc_outer = 0;

    std::size_t index_of(std::uint32_t x, std::uint32_t y) const noexcept {
        return static_cast<std::size_t>(y) * columns + x;
    }
    CellKind at(std::uint32_t x, std::uint32_t y) const noexcept { return static_cast<CellKind>(cells[index_of(x, y)]); }
    bool contains(std::int64_t x, std::int64_t y) const noexcept {
        return x >= 0 && y >= 0 && x < static_cast<std::int64_t>(columns) && y < static_cast<std::int64_t>(rows);
    }
    bool in_the_arc(std::uint32_t x, std::uint32_t y) const noexcept {
        if (x + arc_wall_gap >= rampart.x) {
            return false;
        }
        const std::int64_t dx = 2 * static_cast<std::int64_t>(rampart.x) - (2 * static_cast<std::int64_t>(x) + 1);
        const std::int64_t dy = static_cast<std::int64_t>(rows) - (2 * static_cast<std::int64_t>(y) + 1);
        const std::int64_t distance = dx * dx + dy * dy;
        const std::int64_t inner = 2 * static_cast<std::int64_t>(arc_inner);
        const std::int64_t outer = 2 * static_cast<std::int64_t>(arc_outer);
        return distance >= inner * inner && distance < outer * outer;
    }
    float width() const noexcept { return static_cast<float>(columns) * cell_size; }
    float height() const noexcept { return static_cast<float>(rows) * cell_size; }

    friend bool operator==(const CityMap&, const CityMap&) = default;
};

CityParameters clamp_city_parameters(const CityParameters& requested) noexcept;
CityMap generate_city(std::uint64_t seed, const CityParameters& parameters);
std::vector<std::uint32_t> walking_distances_to_core(const CityMap& city);
std::uint64_t city_fingerprint(const CityMap& city) noexcept;

}
