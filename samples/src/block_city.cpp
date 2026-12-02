#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include "strata/core/hash64.h"
#include "strata/core/pcg32.h"
#include "strata/samples/last_block_city.h"

namespace strata::samples::block {
namespace {

constexpr std::uint32_t city_stream = 0xb10cU;
constexpr std::uint32_t avenue_depth = 2;
constexpr std::uint32_t alley_chance_percent = 40;
constexpr std::uint32_t minimum_alley_block = 7;
constexpr std::uint32_t alley_corner_margin = 2;
constexpr std::uint32_t alley_far_margin = 2;
constexpr std::uint32_t minimum_alley_length = 3;
constexpr std::uint32_t minimum_block_min = 4;
constexpr std::uint32_t maximum_block_min = 12;
constexpr std::uint32_t minimum_block_max = 8;
constexpr std::uint32_t maximum_block_max = 32;
constexpr std::uint32_t unreachable = std::numeric_limits<std::uint32_t>::max();

class CityBuilder {
public:
    CityBuilder(std::uint64_t seed, const CityParameters& parameters)
        : parameters_(parameters), random_(core::Pcg32::for_entity(seed, city_stream, 0)) {
        city_.columns = parameters.map_cells;
        city_.rows = parameters.map_cells;
        city_.cells.assign(static_cast<std::size_t>(city_.columns) * city_.rows,
                           static_cast<std::uint8_t>(CellKind::building));
    }

    CityMap build() {
        raise_rampart();
        subdivide(colony_blocks(), 0);
        carve_alleys();
        carve_plaza();
        open_entrances();
        mark_border();
        open_gates();
        collect_buildings();
        return std::move(city_);
    }

private:
    void fill(const CellRect& rect, CellKind kind) {
        for (std::uint32_t y = rect.y; y < rect.y + rect.height; ++y) {
            for (std::uint32_t x = rect.x; x < rect.x + rect.width; ++x) {
                city_.cells[city_.index_of(x, y)] = static_cast<std::uint8_t>(kind);
            }
        }
    }

    bool walkable_at(std::int64_t x, std::int64_t y) const noexcept {
        return city_.contains(x, y) &&
               is_walkable(city_.at(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)));
    }

    void raise_rampart() {
        const std::uint32_t x = city_.columns * field_percent / 100;
        city_.rampart = CellRect{x, 1, rampart_thickness, city_.rows - 2};
        fill(CellRect{1, 1, x - 1, city_.rows - 2}, CellKind::road);
        fill(CellRect{x + rampart_thickness, 1, street_width, city_.rows - 2}, CellKind::road);
    }

    CellRect colony_blocks() const noexcept {
        const std::uint32_t x = city_.rampart.x + rampart_thickness + street_width;
        return CellRect{x, 1, city_.columns - 1 - x, city_.rows - 2};
    }

    void subdivide(const CellRect& rect, std::uint32_t depth) {
        const bool wide = rect.width > parameters_.block_max;
        const bool tall = rect.height > parameters_.block_max;
        if (!wide && !tall) {
            leaves_.push_back(rect);
            return;
        }
        bool vertical = wide;
        if (wide && tall) {
            vertical = rect.width > rect.height || (rect.width == rect.height && random_.next_bool());
        }
        const std::uint32_t length = vertical ? rect.width : rect.height;
        std::uint32_t road = depth < avenue_depth ? avenue_width : street_width;
        if (length < 2 * parameters_.block_min + road) {
            road = street_width;
        }
        if (length < 2 * parameters_.block_min + road) {
            leaves_.push_back(rect);
            return;
        }
        const std::uint32_t low = parameters_.block_min;
        const std::uint32_t high = length - parameters_.block_min - road;
        std::uint32_t first = std::max(low, length * 3 / 10);
        std::uint32_t last = std::min(high, length * 7 / 10 > road ? length * 7 / 10 - road : 0U);
        if (first > last) {
            first = low;
            last = high;
        }
        const std::uint32_t offset = first + random_.bounded(last - first + 1);
        if (vertical) {
            const CellRect lane{rect.x + offset, rect.y, road, rect.height};
            fill(lane, CellKind::road);
            subdivide(CellRect{rect.x, rect.y, offset, rect.height}, depth + 1);
            subdivide(CellRect{rect.x + offset + road, rect.y, rect.width - offset - road, rect.height}, depth + 1);
            return;
        }
        const CellRect lane{rect.x, rect.y + offset, rect.width, road};
        fill(lane, CellKind::road);
        subdivide(CellRect{rect.x, rect.y, rect.width, offset}, depth + 1);
        subdivide(CellRect{rect.x, rect.y + offset + road, rect.width, rect.height - offset - road}, depth + 1);
    }

    void carve_alley(const CellRect& leaf, std::uint32_t side, std::uint32_t along, std::uint32_t reach) {
        switch (static_cast<MapSide>(side)) {
        case MapSide::north:
            fill(CellRect{leaf.x + along, leaf.y, alley_width, reach}, CellKind::road);
            break;
        case MapSide::south:
            fill(CellRect{leaf.x + along, leaf.y + leaf.height - reach, alley_width, reach}, CellKind::road);
            break;
        case MapSide::west:
            fill(CellRect{leaf.x, leaf.y + along, reach, alley_width}, CellKind::road);
            break;
        case MapSide::east:
            fill(CellRect{leaf.x + leaf.width - reach, leaf.y + along, reach, alley_width}, CellKind::road);
            break;
        }
    }

    bool alley_mouth_is_open(const CellRect& leaf, std::uint32_t side, std::uint32_t along) const noexcept {
        const auto x = static_cast<std::int64_t>(leaf.x);
        const auto y = static_cast<std::int64_t>(leaf.y);
        switch (static_cast<MapSide>(side)) {
        case MapSide::north:
            return walkable_at(x + along, y - 1);
        case MapSide::south:
            return walkable_at(x + along, y + leaf.height);
        case MapSide::west:
            return walkable_at(x - 1, y + along);
        case MapSide::east:
            return walkable_at(x + leaf.width, y + along);
        }
        return false;
    }

    void carve_alleys() {
        for (const CellRect& leaf : leaves_) {
            const std::uint32_t roll = random_.bounded(100);
            const std::uint32_t first_side = random_.bounded(4);
            const std::uint32_t along_roll = random_.next_u32();
            const std::uint32_t reach_roll = random_.next_u32();
            if (roll >= alley_chance_percent || std::min(leaf.width, leaf.height) < minimum_alley_block) {
                continue;
            }
            for (std::uint32_t attempt = 0; attempt < 4; ++attempt) {
                const std::uint32_t side = (first_side + attempt) % 4;
                const bool from_horizontal_edge =
                    static_cast<MapSide>(side) == MapSide::north || static_cast<MapSide>(side) == MapSide::south;
                const std::uint32_t edge_length = from_horizontal_edge ? leaf.width : leaf.height;
                const std::uint32_t depth_length = from_horizontal_edge ? leaf.height : leaf.width;
                const std::uint32_t along_span = edge_length - 2 * alley_corner_margin - alley_width + 1;
                const std::uint32_t along = alley_corner_margin + along_roll % along_span;
                const std::uint32_t longest = depth_length - alley_far_margin;
                const std::uint32_t reach = minimum_alley_length + reach_roll % (longest - minimum_alley_length + 1);
                if (!alley_mouth_is_open(leaf, side, along)) {
                    continue;
                }
                carve_alley(leaf, side, along, reach);
                break;
            }
        }
    }

    bool carve_connector_step(std::int64_t x, std::int64_t y, bool horizontal) {
        bool reached_road = false;
        for (std::uint32_t lane = 0; lane < street_width; ++lane) {
            const std::int64_t cell_x = horizontal ? x : x + lane;
            const std::int64_t cell_y = horizontal ? y + lane : y;
            if (cell_x < 1 || cell_y < 1 || cell_x >= static_cast<std::int64_t>(city_.columns) - 1 ||
                cell_y >= static_cast<std::int64_t>(city_.rows) - 1) {
                return true;
            }
            reached_road = reached_road || walkable_at(cell_x, cell_y);
            city_.cells[city_.index_of(static_cast<std::uint32_t>(cell_x), static_cast<std::uint32_t>(cell_y))] =
                static_cast<std::uint8_t>(CellKind::road);
        }
        return reached_road;
    }

    void carve_connector(std::int64_t x, std::int64_t y, std::int64_t step_x, std::int64_t step_y) {
        const bool horizontal = step_x != 0;
        while (!carve_connector_step(x, y, horizontal)) {
            x += step_x;
            y += step_y;
        }
    }

    void carve_plaza() {
        const std::uint32_t center_x = city_.columns - 1 - plaza_margin - plaza_half;
        const std::uint32_t center_y = city_.rows / 2;
        city_.plaza = CellRect{center_x - plaza_half, center_y - plaza_half, 2 * plaza_half, 2 * plaza_half};
        city_.core = CellRect{center_x - core_half, center_y - core_half, 2 * core_half, 2 * core_half};
        const auto lane = static_cast<std::int64_t>(street_width / 2);
        const auto top = static_cast<std::int64_t>(city_.plaza.y);
        const auto bottom = top + city_.plaza.height;
        carve_connector(static_cast<std::int64_t>(center_x) - lane, top - 1, 0, -1);
        carve_connector(static_cast<std::int64_t>(center_x) - lane, bottom, 0, 1);
        const std::uint32_t inside = city_.rampart.x + rampart_thickness;
        fill(CellRect{inside, center_y - avenue_width / 2, city_.plaza.x - inside, avenue_width}, CellKind::road);
        fill(city_.plaza, CellKind::plaza);
        fill(city_.core, CellKind::core);
    }

    void open_entrances() {
        for (std::uint32_t index = 0; index < parameters_.entrance_count; ++index) {
            const std::uint32_t center = city_.rows * (index + 1) / (parameters_.entrance_count + 1);
            const CellRect entrance{city_.rampart.x, center - entrance_width / 2, rampart_thickness, entrance_width};
            fill(entrance, CellKind::road);
            city_.entrances.push_back(entrance);
        }
    }

    void mark_border() {
        fill(CellRect{0, 0, city_.columns, 1}, CellKind::border);
        fill(CellRect{0, city_.rows - 1, city_.columns, 1}, CellKind::border);
        fill(CellRect{0, 0, 1, city_.rows}, CellKind::border);
        fill(CellRect{city_.columns - 1, 0, 1, city_.rows}, CellKind::border);
    }

    CellRect arc_run(std::uint32_t y) const noexcept {
        std::uint32_t first = 1;
        while (first < city_.rampart.x && !city_.in_the_arc(first, y)) {
            ++first;
        }
        std::uint32_t end = first;
        while (end < city_.rampart.x && city_.in_the_arc(end, y)) {
            ++end;
        }
        return CellRect{first, y, end - first, 1};
    }

    static CellRect bounds_of(const std::vector<CellRect>& runs) noexcept {
        std::uint32_t low_x = runs.front().x;
        std::uint32_t high_x = runs.front().x + runs.front().width;
        for (const CellRect& run : runs) {
            low_x = std::min(low_x, run.x);
            high_x = std::max(high_x, run.x + run.width);
        }
        return CellRect{low_x, runs.front().y, high_x - low_x, runs.back().y + 1 - runs.front().y};
    }

    void open_gates() {
        city_.arc_outer = std::min(city_.rampart.x - 1, city_.rows / 2 - 1);
        city_.arc_inner = city_.arc_outer - std::min(gate_yard_depth, city_.arc_outer / 2);
        const std::uint32_t first_row = city_.rows / 2 - city_.arc_outer;
        const std::uint32_t rows = 2 * city_.arc_outer;
        const std::uint32_t span = rows / parameters_.gate_count;
        for (std::uint32_t index = 0; index < parameters_.gate_count; ++index) {
            const std::uint32_t top = first_row + index * span;
            const std::uint32_t height = index + 1 == parameters_.gate_count ? first_row + rows - top : span;
            GateInfo gate;
            for (std::uint32_t y = top; y < top + height; ++y) {
                const CellRect run = arc_run(y);
                if (run.width > 0) {
                    gate.runs.push_back(run);
                    gate.cell_count += run.width;
                }
            }
            if (gate.runs.empty()) {
                continue;
            }
            const CellRect& middle = gate.runs[gate.runs.size() / 2];
            gate.cells = CellRect{middle.x, middle.y, 1, 1};
            gate.yard = bounds_of(gate.runs);
            city_.gates.push_back(std::move(gate));
        }
    }

    bool row_run_is_free(std::uint32_t x, std::uint32_t y, std::uint32_t width,
                         const std::vector<bool>& claimed) const noexcept {
        for (std::uint32_t column = x; column < x + width; ++column) {
            if (city_.at(column, y) != CellKind::building || claimed[city_.index_of(column, y)]) {
                return false;
            }
        }
        return true;
    }

    void collect_buildings() {
        std::vector<bool> claimed(city_.cells.size(), false);
        for (std::uint32_t y = 0; y < city_.rows; ++y) {
            for (std::uint32_t x = 0; x < city_.columns; ++x) {
                if (city_.at(x, y) != CellKind::building || claimed[city_.index_of(x, y)]) {
                    continue;
                }
                std::uint32_t width = 1;
                while (x + width < city_.columns && row_run_is_free(x + width, y, 1, claimed)) {
                    ++width;
                }
                std::uint32_t height = 1;
                while (y + height < city_.rows && row_run_is_free(x, y + height, width, claimed)) {
                    ++height;
                }
                for (std::uint32_t row = y; row < y + height; ++row) {
                    for (std::uint32_t column = x; column < x + width; ++column) {
                        claimed[city_.index_of(column, row)] = true;
                    }
                }
                city_.buildings.push_back(CellRect{x, y, width, height});
            }
        }
    }

    CityParameters parameters_;
    core::Pcg32 random_;
    CityMap city_;
    std::vector<CellRect> leaves_;
};

}

CityParameters clamp_city_parameters(const CityParameters& requested) noexcept {
    CityParameters result;
    result.map_cells = std::clamp(requested.map_cells, minimum_map_cells, maximum_map_cells);
    result.block_min = std::clamp(requested.block_min, minimum_block_min, maximum_block_min);
    result.block_max = std::clamp(std::max(requested.block_max, 2 * result.block_min + street_width),
                                  minimum_block_max, maximum_block_max);
    result.gate_count = std::clamp(requested.gate_count, minimum_gates, maximum_gates);
    result.entrance_count = std::clamp(requested.entrance_count, minimum_entrances, maximum_entrances);
    return result;
}

CityMap generate_city(std::uint64_t seed, const CityParameters& parameters) {
    return CityBuilder(seed, clamp_city_parameters(parameters)).build();
}

std::vector<std::uint32_t> walking_distances_to_core(const CityMap& city) {
    std::vector<std::uint32_t> distances(city.cells.size(), unreachable);
    std::vector<std::uint32_t> frontier;
    for (std::uint32_t y = city.core.y; y < city.core.y + city.core.height; ++y) {
        for (std::uint32_t x = city.core.x; x < city.core.x + city.core.width; ++x) {
            distances[city.index_of(x, y)] = 0;
            frontier.push_back(static_cast<std::uint32_t>(city.index_of(x, y)));
        }
    }
    constexpr std::int64_t step_x[4] = {0, 1, 0, -1};
    constexpr std::int64_t step_y[4] = {-1, 0, 1, 0};
    for (std::size_t head = 0; head < frontier.size(); ++head) {
        const std::uint32_t cell = frontier[head];
        const auto x = static_cast<std::int64_t>(cell % city.columns);
        const auto y = static_cast<std::int64_t>(cell / city.columns);
        for (std::size_t direction = 0; direction < 4; ++direction) {
            const std::int64_t next_x = x + step_x[direction];
            const std::int64_t next_y = y + step_y[direction];
            if (!city.contains(next_x, next_y)) {
                continue;
            }
            const std::size_t next =
                city.index_of(static_cast<std::uint32_t>(next_x), static_cast<std::uint32_t>(next_y));
            if (distances[next] != unreachable || !is_walkable(static_cast<CellKind>(city.cells[next]))) {
                continue;
            }
            distances[next] = distances[cell] + 1;
            frontier.push_back(static_cast<std::uint32_t>(next));
        }
    }
    return distances;
}

std::uint64_t city_fingerprint(const CityMap& city) noexcept {
    core::Hash64Stream stream;
    stream.update_value(city.columns);
    stream.update_value(city.rows);
    stream.update(city.cells.data(), city.cells.size());
    for (const GateInfo& gate : city.gates) {
        stream.update_value(gate.cells.x);
        stream.update_value(gate.cells.y);
        stream.update_value(gate.cells.width);
        stream.update_value(gate.cells.height);
        stream.update_value(gate.yard.x);
        stream.update_value(gate.yard.y);
        stream.update_value(gate.yard.width);
        stream.update_value(gate.yard.height);
        stream.update_value(gate.cell_count);
    }
    stream.update_value(city.arc_inner);
    stream.update_value(city.arc_outer);
    stream.update_value(city.rampart.x);
    stream.update_value(static_cast<std::uint32_t>(city.entrances.size()));
    return stream.digest();
}

}
