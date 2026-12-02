#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <queue>
#include <span>
#include <utility>
#include <vector>

#include "block_components.h"
#include "block_kernels.h"
#include "block_placement.h"
#include "block_script.h"
#include "sample_catalog_fixture.h"
#include "strata/core/pcg32.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/samples/last_block.h"
#include "strata/samples/last_block_city.h"
#include "strata/samples/last_block_flow.h"
#include "strata/sim/fixed_step_loop.h"
#include "strata/sim/recording.h"
#include "strata/sim/scene_run.h"

namespace {

namespace block = strata::samples::block;
using block::CellKind;
using block::CellRect;
using block::CityMap;
using block::CityParameters;
using block::FlowCosts;
using block::FlowField;
using strata::sim::SceneRunSpec;
using strata::sim::SceneState;

constexpr std::uint32_t small_map = 64;

std::unique_ptr<strata::jobs::ThreadPool> make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return std::make_unique<strata::jobs::ThreadPool>(options);
}

const strata::sim::SceneDefinition& block_scene() {
    const strata::sim::SceneDefinition* scene = strata::tests::full_catalog().find(block::scene_name);
    REQUIRE(scene != nullptr);
    return *scene;
}

struct Setup {
    std::uint64_t seed = 1;
    std::uint32_t stress_walkers = 0;
    double wood_walls = 24.0;
    double gunners = 12.0;
    bool autoplay = false;
    double gates = 4.0;
    double wall_detour = 0.0;
    double brick_walls = 16.0;
    double rocketeers = 4.0;
    double patience = 20.0;
    std::uint32_t map_cells = small_map;
    double entrances = 1.0;
};

SceneRunSpec small_spec(const Setup& setup) {
    SceneRunSpec spec;
    spec.scene = &block_scene();
    spec.seed = setup.seed;
    spec.entity_count = setup.stress_walkers;
    const bool small = setup.map_cells == small_map;
    spec.parameters = {static_cast<double>(setup.map_cells), small ? 4.0 : 6.0, small ? 10.0 : 14.0, setup.gates,
                       setup.wood_walls, setup.gunners, setup.autoplay ? 1.0 : 0.0, setup.wall_detour,
                       setup.brick_walls, setup.rocketeers, setup.patience, setup.entrances};
    return spec;
}

struct Cell {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

class Player {
public:
    explicit Player(const Setup& setup, strata::jobs::ThreadPool* pool = nullptr)
        : state_(strata::sim::make_scene_state(small_spec(setup), pool)) {}

    block::CommandResult send(block::CommandKind kind, Cell to = {}, Cell from = {}) {
        serial_ = (serial_ + 1) % block::command_serial_modulus;
        strata::sim::queue_component_edit(
            state_, block::command_edit(block::encode_command(block::PlayerCommand{kind, to.x, to.y, from.x, from.y, serial_})));
        run(1);
        return summary().last_result;
    }

    block::CommandResult fill_cells(const CellRect& cells, block::CommandKind kind) {
        block::CommandResult result = block::CommandResult::none;
        for (std::uint32_t y = cells.y; y < cells.y + cells.height; ++y) {
            for (std::uint32_t x = cells.x; x < cells.x + cells.width; ++x) {
                result = send(kind, Cell{x, y});
                if (result != block::CommandResult::accepted) {
                    return result;
                }
            }
        }
        return result;
    }

    void run(std::uint64_t ticks) { strata::sim::run_fixed_steps(block_scene(), state_, ticks); }
    block::Summary summary() const { return block::summarize(*state_.simulation); }
    const CityMap& city() const { return *block::city_of(*state_.simulation); }
    SceneState& state() { return state_; }
    const strata::sim::SceneSimulation& simulation() const { return *state_.simulation; }

private:
    SceneState state_;
    std::uint32_t serial_ = 0;
};

bool is_kind(const CityMap& city, std::int64_t x, std::int64_t y, CellKind kind) {
    return city.contains(x, y) && city.at(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)) == kind;
}

bool is_solid_kind(const CityMap& city, std::int64_t x, std::int64_t y) {
    return is_kind(city, x, y, CellKind::building) || is_kind(city, x, y, CellKind::border);
}

std::vector<Cell> street_gap_cells(const CityMap& city) {
    std::vector<Cell> cells;
    for (std::uint32_t y = 2; y + 2 < city.rows; ++y) {
        for (std::uint32_t x = 2; x + 3 < city.columns; ++x) {
            if (is_solid_kind(city, x - 1, y) && is_kind(city, x, y, CellKind::road) &&
                is_kind(city, x + 1, y, CellKind::road) && is_solid_kind(city, x + 2, y) &&
                is_kind(city, x, y - 1, CellKind::road) && is_kind(city, x, y + 1, CellKind::road)) {
                cells.push_back(Cell{x, y});
            }
        }
    }
    return cells;
}

std::vector<Cell> cells_of_kind(const CityMap& city, CellKind kind) {
    std::vector<Cell> cells;
    for (std::uint32_t y = 0; y < city.rows; ++y) {
        for (std::uint32_t x = 0; x < city.columns; ++x) {
            if (city.at(x, y) == kind) {
                cells.push_back(Cell{x, y});
            }
        }
    }
    return cells;
}

CellRect outer_column(const CellRect& entrance) {
    return CellRect{entrance.x, entrance.y, 1, entrance.height};
}

bool in_gate_yard(const block::GateInfo& gate, float x, float y, float margin) {
    for (const CellRect& run : gate.runs) {
        const float low_x = static_cast<float>(run.x) * block::cell_size - margin;
        const float high_x = static_cast<float>(run.x + run.width) * block::cell_size + margin;
        const float low_y = static_cast<float>(run.y) * block::cell_size - margin;
        const float high_y = static_cast<float>(run.y + 1) * block::cell_size + margin;
        if (x >= low_x && x <= high_x && y >= low_y && y <= high_y) {
            return true;
        }
    }
    return false;
}

std::vector<Cell> rampart_posts(const CityMap& city, std::uint32_t column, std::uint32_t first, std::uint32_t count) {
    const CellRect& entrance = city.entrances[0];
    std::vector<Cell> posts;
    for (std::uint32_t index = 0; index < count; ++index) {
        const std::uint32_t distance = first + index / 2;
        posts.push_back(Cell{entrance.x + column, index % 2 == 0 ? entrance.y - 1 - distance
                                                                 : entrance.y + entrance.height + distance});
    }
    return posts;
}

std::vector<CityParameters> city_parameter_cases() {
    return {CityParameters{64, 4, 10, 3},  CityParameters{96, 6, 14, 4},   CityParameters{192, 6, 14, 4},
            CityParameters{192, 8, 20, 6}, CityParameters{128, 12, 14, 5}, CityParameters{320, 5, 12, 6}};
}

std::uint32_t reference_penalty(std::uint8_t flags, const FlowCosts& costs) {
    return ((flags & block::cell_wall) != 0 ? costs.wall_penalty : 0U) +
           ((flags & block::cell_unit) != 0 ? costs.unit_penalty : 0U);
}

struct ReferenceFlow {
    std::vector<std::uint32_t> distances;
    std::vector<std::uint8_t> cells;
};

struct ReferenceGrid {
    std::span<const std::uint8_t> flags;
    std::int64_t columns = 0;
    std::int64_t rows = 0;

    bool inside(std::int64_t x, std::int64_t y) const { return x >= 0 && y >= 0 && x < columns && y < rows; }
    std::uint8_t at(std::int64_t x, std::int64_t y) const { return flags[static_cast<std::size_t>(y * columns + x)]; }

    bool can_step(std::int64_t x, std::int64_t y, std::int64_t dx, std::int64_t dy) const {
        if (!inside(x + dx, y + dy) || (at(x + dx, y + dy) & block::cell_solid) != 0) {
            return false;
        }
        if (dx == 0 || dy == 0) {
            return true;
        }
        return ((at(x + dx, y) | at(x, y + dy)) & block::cell_blocking) == 0;
    }
};

ReferenceFlow reference_flow(const FlowField& field, const FlowCosts& costs) {
    const ReferenceGrid grid{field.flags(), field.columns(), field.rows()};
    const std::size_t count = field.flags().size();
    ReferenceFlow result;
    result.distances.assign(count, block::flow_unreachable);
    result.cells.assign(count, 0);
    using Entry = std::pair<std::uint32_t, std::uint32_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
    for (std::uint32_t cell = 0; cell < count; ++cell) {
        if ((field.flags()[cell] & block::cell_core) != 0) {
            result.distances[cell] = 0;
            queue.push({0, cell});
        }
    }
    while (!queue.empty()) {
        const auto [distance, cell] = queue.top();
        queue.pop();
        if (distance != result.distances[cell]) {
            continue;
        }
        const std::int64_t x = cell % grid.columns;
        const std::int64_t y = cell / grid.columns;
        for (std::uint32_t direction = 1; direction <= block::flow_direction_count; ++direction) {
            const std::int64_t dx = block::flow_step_x[direction];
            const std::int64_t dy = block::flow_step_y[direction];
            if (!grid.can_step(x, y, dx, dy) || (grid.at(x + dx, y + dy) & block::cell_core) != 0) {
                continue;
            }
            const auto next = static_cast<std::uint32_t>((y + dy) * grid.columns + x + dx);
            const std::uint32_t step = dx != 0 && dy != 0 ? costs.diagonal : costs.straight;
            const std::uint32_t candidate = distance + step + reference_penalty(grid.at(x, y), costs);
            if (candidate < result.distances[next]) {
                result.distances[next] = candidate;
                queue.push({candidate, next});
            }
        }
    }
    for (std::uint32_t cell = 0; cell < count; ++cell) {
        const std::uint8_t flags = field.flags()[cell] & block::cell_flag_mask;
        std::uint32_t best = block::flow_unreachable;
        std::uint32_t chosen = 0;
        const std::int64_t x = cell % grid.columns;
        const std::int64_t y = cell / grid.columns;
        if ((flags & (block::cell_solid | block::cell_core)) == 0) {
            for (std::uint32_t direction = 1; direction <= block::flow_direction_count; ++direction) {
                const std::int64_t dx = block::flow_step_x[direction];
                const std::int64_t dy = block::flow_step_y[direction];
                if (!grid.can_step(x, y, dx, dy)) {
                    continue;
                }
                const auto next = static_cast<std::size_t>((y + dy) * grid.columns + x + dx);
                if (result.distances[next] == block::flow_unreachable) {
                    continue;
                }
                const std::uint32_t step = dx != 0 && dy != 0 ? costs.diagonal : costs.straight;
                const std::uint32_t candidate =
                    result.distances[next] + step + reference_penalty(grid.at(x + dx, y + dy), costs);
                if (candidate < best) {
                    best = candidate;
                    chosen = direction;
                }
            }
        }
        result.cells[cell] = static_cast<std::uint8_t>(flags | chosen);
    }
    return result;
}

void scatter_obstacles(FlowField& field, const CityMap& city, std::uint64_t seed, std::uint32_t walls,
                       std::uint32_t units) {
    strata::core::Pcg32 random(seed, 77);
    std::vector<std::uint32_t> roads;
    for (std::uint32_t cell = 0; cell < city.cells.size(); ++cell) {
        if (static_cast<CellKind>(city.cells[cell]) == CellKind::road) {
            roads.push_back(cell);
        }
    }
    REQUIRE(roads.size() > walls + units);
    for (std::uint32_t index = 0; index < walls + units; ++index) {
        const std::uint32_t cell = roads[random.bounded(static_cast<std::uint32_t>(roads.size()))];
        field.flags()[cell] |= index < walls ? block::cell_wall : block::cell_unit;
    }
}

std::uint32_t follow_flow_to_core(const FlowField& field, const FlowCosts& costs, std::uint32_t start) {
    std::uint32_t cell = start;
    std::uint32_t cost = 0;
    for (std::size_t steps = 0; steps < field.cells().size(); ++steps) {
        if ((field.cells()[cell] & block::cell_core) != 0) {
            return cost;
        }
        const std::uint32_t direction = field.cells()[cell] & block::flow_direction_mask;
        if (direction == 0) {
            return block::flow_unreachable;
        }
        const auto x = static_cast<std::int64_t>(cell % field.columns()) + block::flow_step_x[direction];
        const auto y = static_cast<std::int64_t>(cell / field.columns()) + block::flow_step_y[direction];
        cell = static_cast<std::uint32_t>(y * field.columns() + x);
        cost += (block::flow_direction_is_diagonal(direction) ? costs.diagonal : costs.straight) +
                reference_penalty(field.flags()[cell], costs);
    }
    return block::flow_unreachable;
}


class Defence {
public:
    explicit Defence(std::uint64_t seed, strata::jobs::ThreadPool* pool = nullptr) {
        SceneRunSpec spec;
        spec.scene = &block_scene();
        spec.seed = seed;
        state_ = strata::sim::make_scene_state(spec, pool);
    }

    void run(std::uint64_t ticks) { strata::sim::run_fixed_steps(block_scene(), state_, ticks); }

    void run_until_defence() {
        while (summary().phase == block::Phase::build) {
            run(1);
        }
    }

    block::Summary summary() const { return block::summarize(*state_.simulation); }
    const CityMap& city() const { return *block::city_of(*state_.simulation); }
    const strata::sim::SceneSimulation& simulation() const { return *state_.simulation; }
    SceneState& state() { return state_; }

private:
    SceneState state_;
};

bool gate_path_meets_a_wall(const CityMap& city, std::span<const std::uint8_t> cells, const block::GateInfo& gate) {
    std::uint32_t x = gate.cells.x;
    std::uint32_t y = gate.cells.y;
    for (std::size_t step = 0; step < cells.size(); ++step) {
        const std::uint8_t cell = cells[city.index_of(x, y)];
        const std::uint32_t direction = cell & block::flow_direction_mask;
        if ((cell & block::cell_wall) != 0) {
            return true;
        }
        if ((cell & block::cell_core) != 0 || direction == 0) {
            return false;
        }
        x = static_cast<std::uint32_t>(static_cast<std::int64_t>(x) + block::flow_step_x[direction]);
        y = static_cast<std::uint32_t>(static_cast<std::int64_t>(y) + block::flow_step_y[direction]);
    }
    return false;
}

struct Crowd {
    std::uint32_t walkers = 0;
    std::uint32_t deep_overlaps = 0;
};

float walker_radius_of(const strata::sim::DrawItem& item) {
    if (item.entity.is_null() || item.layer != strata::sim::DrawLayer::body || item.color.a != 255) {
        return 0.0F;
    }
    for (const block::WalkerDefinition& definition : block::walker_definitions) {
        const auto lifted = [](std::uint8_t channel) {
            return static_cast<std::uint8_t>(channel + (255 - channel) * 3 / 5);
        };
        const bool plain = item.color.r == definition.color.r && item.color.g == definition.color.g &&
                           item.color.b == definition.color.b;
        const bool pale = item.color.r == lifted(definition.color.r) && item.color.g == lifted(definition.color.g) &&
                          item.color.b == lifted(definition.color.b);
        if (plain || pale) {
            return definition.radius;
        }
    }
    return 0.0F;
}

bool is_walker_item(const strata::sim::DrawItem& item) {
    return walker_radius_of(item) > 0.0F;
}

Crowd crowd_around(const strata::sim::SceneSimulation& simulation, const block::CellRect& wall, float reach) {
    strata::sim::DrawList list;
    block::collect_draw_list(simulation, list);
    const float center_x = (static_cast<float>(wall.x) + static_cast<float>(wall.width) * 0.5F) * block::cell_size;
    const float center_y = (static_cast<float>(wall.y) + static_cast<float>(wall.height) * 0.5F) * block::cell_size;
    std::vector<strata::sim::DrawItem> near;
    for (std::size_t index = list.fixed_count; index < list.items.size(); ++index) {
        const strata::sim::DrawItem& item = list.items[index];
        if (is_walker_item(item) && std::abs(item.x - center_x) <= reach && std::abs(item.y - center_y) <= reach) {
            near.push_back(item);
        }
    }
    Crowd crowd;
    crowd.walkers = static_cast<std::uint32_t>(near.size());
    for (std::size_t first = 0; first < near.size(); ++first) {
        for (std::size_t second = first + 1; second < near.size(); ++second) {
            const float dx = near[first].x - near[second].x;
            const float dy = near[first].y - near[second].y;
            const float touching = walker_radius_of(near[first]) + walker_radius_of(near[second]);
            crowd.deep_overlaps += dx * dx + dy * dy < 0.25F * touching * touching ? 1U : 0U;
        }
    }
    return crowd;
}

}

TEST_CASE("the same seed and parameters give the same city and another seed gives another") {
    for (const CityParameters& parameters : city_parameter_cases()) {
        const CityMap first = block::generate_city(7, parameters);
        const CityMap second = block::generate_city(7, parameters);
        const CityMap other = block::generate_city(8, parameters);
        CHECK(first == second);
        CHECK(block::city_fingerprint(first) == block::city_fingerprint(second));
        CHECK_FALSE(first == other);
        CHECK(block::city_fingerprint(first) != block::city_fingerprint(other));
    }
}

TEST_CASE("every gate has a yard of open cells on the arc around the entrance") {
    for (const std::uint64_t seed : {1ULL, 2ULL, 3ULL, 4ULL}) {
        for (const CityParameters& parameters : city_parameter_cases()) {
            INFO("seed " << seed << " map " << parameters.map_cells << " gates " << parameters.gate_count);
            const CityMap city = block::generate_city(seed, parameters);
            REQUIRE(city.gates.size() == parameters.gate_count);
            CHECK(city.arc_outer == std::min(city.rampart.x - 1, city.rows / 2 - 1));
            CHECK(city.arc_inner + block::gate_yard_depth == city.arc_outer);
            const float center_x = static_cast<float>(city.rampart.x) * block::cell_size;
            const float center_y = city.height() * 0.5F;
            std::vector<std::uint8_t> owned(city.cells.size(), 0);
            for (const block::GateInfo& gate : city.gates) {
                REQUIRE_FALSE(gate.runs.empty());
                CHECK(gate.side == block::MapSide::west);
                CHECK(gate.cell_count >= 4 * block::gate_yard_depth);
                CHECK(in_gate_yard(gate, (static_cast<float>(gate.cells.x) + 0.5F) * block::cell_size,
                                   (static_cast<float>(gate.cells.y) + 0.5F) * block::cell_size, 0.0F));
                std::uint32_t counted = 0;
                for (const CellRect& run : gate.runs) {
                    CHECK(run.height == 1);
                    CHECK(run.x >= gate.yard.x);
                    CHECK(run.x + run.width <= gate.yard.x + gate.yard.width);
                    CHECK(run.y >= gate.yard.y);
                    CHECK(run.y < gate.yard.y + gate.yard.height);
                    CHECK(run.x + run.width + block::arc_wall_gap <= city.rampart.x);
                    for (std::uint32_t x = run.x; x < run.x + run.width; ++x) {
                        ++counted;
                        ++owned[city.index_of(x, run.y)];
                        CHECK(city.at(x, run.y) == CellKind::road);
                        const float dx = center_x - (static_cast<float>(x) + 0.5F) * block::cell_size;
                        const float dy = center_y - (static_cast<float>(run.y) + 0.5F) * block::cell_size;
                        const float inner = static_cast<float>(city.arc_inner) * block::cell_size - 0.01F;
                        const float outer = static_cast<float>(city.arc_outer) * block::cell_size + 0.01F;
                        CHECK(dx * dx + dy * dy >= inner * inner);
                        CHECK(dx * dx + dy * dy < outer * outer);
                    }
                }
                CHECK(counted == gate.cell_count);
            }
            std::uint32_t wrong = 0;
            for (std::uint32_t y = 0; y < city.rows; ++y) {
                for (std::uint32_t x = 0; x < city.columns; ++x) {
                    wrong += owned[city.index_of(x, y)] != (city.in_the_arc(x, y) ? 1 : 0) ? 1U : 0U;
                }
            }
            CHECK(wrong == 0);
        }
    }
}

TEST_CASE("every generated city has all its gates and each gate reaches the core") {
    for (const CityParameters& parameters : city_parameter_cases()) {
        for (std::uint64_t seed = 1; seed <= 12; ++seed) {
            INFO("map " << parameters.map_cells << " seed " << seed);
            const CityMap city = block::generate_city(seed, parameters);
            REQUIRE(city.gates.size() == parameters.gate_count);
            REQUIRE(city.gates.size() >= block::minimum_gates);
            REQUIRE(city.gates.size() <= block::maximum_gates);
            const std::vector<std::uint32_t> distances = block::walking_distances_to_core(city);
            for (const block::GateInfo& gate : city.gates) {
                CHECK(city.at(gate.cells.x, gate.cells.y) == CellKind::road);
                CHECK(distances[city.index_of(gate.cells.x, gate.cells.y)] != block::flow_unreachable);
            }
            std::size_t unreachable_roads = 0;
            for (std::size_t cell = 0; cell < city.cells.size(); ++cell) {
                if (block::is_walkable(static_cast<CellKind>(city.cells[cell])) &&
                    distances[cell] == block::flow_unreachable) {
                    ++unreachable_roads;
                }
            }
            CHECK(unreachable_roads == 0);
        }
    }
}

TEST_CASE("buildings cover exactly the building cells and never a road") {
    for (const CityParameters& parameters : city_parameter_cases()) {
        for (std::uint64_t seed = 1; seed <= 6; ++seed) {
            INFO("map " << parameters.map_cells << " seed " << seed);
            const CityMap city = block::generate_city(seed, parameters);
            std::vector<std::uint8_t> covered(city.cells.size(), 0);
            for (const CellRect& building : city.buildings) {
                REQUIRE(building.x + building.width <= city.columns);
                REQUIRE(building.y + building.height <= city.rows);
                for (std::uint32_t y = building.y; y < building.y + building.height; ++y) {
                    for (std::uint32_t x = building.x; x < building.x + building.width; ++x) {
                        ++covered[city.index_of(x, y)];
                    }
                }
            }
            std::size_t wrong = 0;
            std::size_t roads = 0;
            for (std::size_t cell = 0; cell < city.cells.size(); ++cell) {
                const CellKind kind = static_cast<CellKind>(city.cells[cell]);
                const std::uint8_t expected = kind == CellKind::building ? 1 : 0;
                wrong += covered[cell] != expected ? 1U : 0U;
                roads += block::is_walkable(kind) ? 1U : 0U;
            }
            CHECK(wrong == 0);
            CHECK(roads * 10 > city.cells.size());
            CHECK(city.at(city.core.x, city.core.y) == CellKind::core);
        }
    }
}

TEST_CASE("the flow field equals a heap based reference for several seeds and obstacle layouts") {
    const FlowCosts costs;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        const CityMap city = block::generate_city(seed, CityParameters{96, 5, 12, 4});
        for (const std::uint32_t walls : {0U, 12U, 60U}) {
            INFO("seed " << seed << " walls " << walls);
            FlowField field;
            field.load_static_flags(city);
            scatter_obstacles(field, city, seed * 31 + walls, walls, walls / 3);
            field.rebuild(costs);
            const ReferenceFlow reference = reference_flow(field, costs);
            CHECK(std::equal(reference.distances.begin(), reference.distances.end(), field.distances().begin()));
            CHECK(std::equal(reference.cells.begin(), reference.cells.end(), field.cells().begin()));
            for (const block::GateInfo& gate : city.gates) {
                const auto start = static_cast<std::uint32_t>(city.index_of(gate.cells.x, gate.cells.y));
                REQUIRE(field.distances()[start] != block::flow_unreachable);
                CHECK(follow_flow_to_core(field, costs, start) == field.distances()[start]);
            }
        }
    }
}

TEST_CASE("the flow field is identical for every thread count", "[cross_thread]") {
    const FlowCosts costs;
    for (std::uint64_t seed = 1; seed <= 3; ++seed) {
        const CityMap city = block::generate_city(seed, CityParameters{192, 6, 14, 5});
        FlowField sequential;
        sequential.load_static_flags(city);
        scatter_obstacles(sequential, city, seed, 40, 12);
        sequential.rebuild(costs);
        for (const std::uint32_t threads : {1U, 2U, 4U, 8U, 14U}) {
            INFO("seed " << seed << " threads " << threads);
            const std::unique_ptr<strata::jobs::ThreadPool> pool = make_pool(threads);
            FlowField parallel;
            parallel.load_static_flags(city);
            scatter_obstacles(parallel, city, seed, 40, 12);
            pool->enter([&](strata::jobs::TaskContext task) { parallel.rebuild_parallel(costs, task); });
            CHECK(std::equal(sequential.cells().begin(), sequential.cells().end(), parallel.cells().begin()));
            CHECK(std::equal(sequential.distances().begin(), sequential.distances().end(),
                             parallel.distances().begin()));
        }
    }
}

TEST_CASE("the horde gates lie in the field and only the entrances cross the rampart into the colony") {
    for (const CityParameters& parameters : city_parameter_cases()) {
        for (const std::uint32_t entrances : {1U, 2U, 3U}) {
            for (std::uint64_t seed = 1; seed <= 4; ++seed) {
                INFO("map " << parameters.map_cells << " entrances " << entrances << " seed " << seed);
                CityParameters with_entrances = parameters;
                with_entrances.entrance_count = entrances;
                const CityMap city = block::generate_city(seed, with_entrances);
                const CellRect& rampart = city.rampart;
                REQUIRE(city.entrances.size() == entrances);
                CHECK(rampart.x == city.columns * block::field_percent / 100);
                CHECK(rampart.width == block::rampart_thickness);
                CHECK(rampart.y == 1);
                CHECK(rampart.height == city.rows - 2);
                CHECK(city.plaza.x > rampart.x + rampart.width);
                CHECK(city.plaza.x + city.plaza.width + block::plaza_margin == city.columns - 1);
                CHECK(city.core.x > city.plaza.x);
                for (const block::GateInfo& gate : city.gates) {
                    CHECK(gate.yard.x >= 1);
                    CHECK(gate.yard.x + gate.yard.width + block::arc_wall_gap <= rampart.x);
                    CHECK(gate.yard.y >= 1);
                    CHECK(gate.yard.y + gate.yard.height <= city.rows - 1);
                }
                std::uint32_t open_cells = 0;
                for (std::uint32_t y = rampart.y; y < rampart.y + rampart.height; ++y) {
                    for (std::uint32_t x = rampart.x; x < rampart.x + rampart.width; ++x) {
                        const bool in_an_entrance =
                            std::any_of(city.entrances.begin(), city.entrances.end(),
                                        [x, y](const CellRect& entrance) { return block::rect_holds(entrance, x, y); });
                        CHECK((city.at(x, y) == CellKind::road) == in_an_entrance);
                        CHECK((city.at(x, y) == CellKind::building) == !in_an_entrance);
                        open_cells += in_an_entrance ? 1U : 0U;
                    }
                }
                CHECK(open_cells == entrances * block::entrance_width * block::rampart_thickness);
                std::uint32_t field_cells = 0;
                for (std::uint32_t y = 1; y + 1 < city.rows; ++y) {
                    for (std::uint32_t x = 1; x < rampart.x; ++x) {
                        field_cells += city.at(x, y) == CellKind::road ? 1U : 0U;
                    }
                }
                CHECK(field_cells == (rampart.x - 1) * (city.rows - 2));
            }
        }
    }
}

TEST_CASE("the scene stores the flow field of its city in its tiles") {
    Player player(Setup{.seed = 5});
    const CityMap& city = player.city();
    CHECK(city == block::generate_city(5, CityParameters{small_map, 4, 10, 4}));
    FlowField field;
    field.load_static_flags(city);
    field.rebuild(FlowCosts{});
    const std::vector<std::uint8_t> stored = block::flow_cells_of(player.simulation());
    REQUIRE(stored.size() == field.cells().size());
    CHECK(std::equal(stored.begin(), stored.end(), field.cells().begin()));
}

TEST_CASE("the last block schedule has the documented stage layout") {
    Player player(Setup{});
    const strata::ecs::Scheduler& scheduler = player.simulation().scheduler();
    REQUIRE(scheduler.system_count() == 10);
    CHECK(scheduler.layout().stage_of_system == std::vector<std::uint32_t>{0, 1, 1, 0, 2, 2, 1, 3, 4, 5});
}

TEST_CASE("commands survive the round trip through the control bits") {
    const block::PlayerCommand command{block::CommandKind::move_unit, 511, 7, 300, 4095, 4001};
    CHECK(block::decode_command(block::encode_command(command)) == command);
    CHECK(block::decode_command(0).kind == block::CommandKind::none);
    CHECK(block::decode_command(15).kind == block::CommandKind::none);
}

TEST_CASE("a line of fire is blocked by buildings and walls and leaves the roof it starts on") {
    std::vector<block::FlowTile> storage(1);
    storage[0].cells.fill(0);
    const auto set_cell = [&storage](std::uint32_t x, std::uint32_t y, std::uint8_t flags) {
        storage[0].cells[y * block::tile_side + x] = flags;
    };
    for (std::uint32_t x = 4; x <= 6; ++x) {
        set_cell(x, 10, block::cell_solid);
    }
    set_cell(12, 10, block::cell_wall);
    set_cell(20, 10, block::cell_unit);
    const block::FlowTile* tiles[1] = {storage.data()};
    const block::TileTable table{tiles, 1, block::tile_side, block::tile_side};
    const auto center = [](std::uint32_t x, std::uint32_t y) { return block::cell_center(x, y); };
    CHECK(block::line_of_fire_is_clear(table, center(1, 3), center(25, 3), false));
    CHECK(block::line_of_fire_is_clear(table, center(1, 12), center(25, 30), false));
    CHECK_FALSE(block::line_of_fire_is_clear(table, center(1, 10), center(9, 10), false));
    CHECK_FALSE(block::line_of_fire_is_clear(table, center(9, 10), center(15, 10), false));
    CHECK(block::line_of_fire_is_clear(table, center(15, 10), center(25, 10), false));
    CHECK(block::line_of_fire_is_clear(table, center(5, 10), center(9, 10), true));
    CHECK(block::line_of_fire_is_clear(table, center(5, 10), center(5, 2), true));
    CHECK_FALSE(block::line_of_fire_is_clear(table, center(5, 10), center(15, 10), true));
    CHECK_FALSE(block::line_of_fire_is_clear(table, center(1, 9), center(9, 11), false));
    CHECK(block::line_of_fire_is_clear(table, center(8, 8), center(8, 8), false));
}

TEST_CASE("a wall takes one free road or plaza cell, before the start or while the defence is paused") {
    Player player(Setup{.seed = 3});
    const CityMap& city = player.city();
    const std::vector<Cell> gaps = street_gap_cells(city);
    REQUIRE(gaps.size() > 4);
    CHECK(player.summary().phase == block::Phase::build);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[0]) == block::CommandResult::accepted);
    player.run(1);
    block::Summary summary = player.summary();
    CHECK(summary.walls == 1);
    CHECK(summary.walls_used == 1);
    CHECK(summary.flow_rebuilds == 1);
    const Cell square{city.plaza.x + 1, city.plaza.y + 1};
    CHECK(player.send(block::CommandKind::place_brick_wall, square) == block::CommandResult::accepted);
    std::vector<block::WallView> walls = block::walls_of(player.simulation());
    REQUIRE(walls.size() == 2);
    CHECK(walls[0].cells == CellRect{gaps[0].x, gaps[0].y, 1, 1});
    CHECK(walls[0].kind == block::wood_wall_kind);
    CHECK(walls[0].health == block::wall_definitions[block::wood_wall_kind].health);
    CHECK(walls[1].cells == CellRect{square.x, square.y, 1, 1});
    CHECK(walls[1].kind == block::brick_wall_kind);
    CHECK(walls[1].health == block::wall_definitions[block::brick_wall_kind].health);
    CHECK(walls[1].health > walls[0].health);
    const std::vector<std::uint8_t> cells = block::flow_cells_of(player.simulation());
    CHECK((cells[city.index_of(gaps[0].x, gaps[0].y)] & block::cell_wall) != 0);
    CHECK((cells[city.index_of(gaps[0].x + 1, gaps[0].y)] & block::cell_wall) == 0);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[0]) == block::CommandResult::occupied);
    CHECK(player.send(block::CommandKind::place_brick_wall, gaps[0]) == block::CommandResult::occupied);
    CHECK(player.send(block::CommandKind::place_wood_wall, cells_of_kind(city, CellKind::building)[0]) ==
          block::CommandResult::outside);
    CHECK(player.send(block::CommandKind::place_wood_wall, Cell{city.core.x, city.core.y}) ==
          block::CommandResult::outside);
    CHECK(player.send(block::CommandKind::place_wood_wall, Cell{4000, 4000}) == block::CommandResult::outside);
    CHECK(player.send(block::CommandKind::remove_wall, gaps[0]) == block::CommandResult::accepted);
    player.run(1);
    summary = player.summary();
    CHECK(summary.walls == 1);
    CHECK(summary.walls_used_by_kind[block::wood_wall_kind] == 0);
    CHECK(summary.walls_used_by_kind[block::brick_wall_kind] == 1);
    CHECK(player.send(block::CommandKind::remove_wall, gaps[0]) == block::CommandResult::nothing_there);
    CHECK(player.send(block::CommandKind::pause_defence) == block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    CHECK(player.summary().phase == block::Phase::defence);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[2]) == block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::remove_wall, square) == block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::pause_defence) == block::CommandResult::accepted);
    CHECK(player.summary().phase == block::Phase::paused);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[2]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::remove_wall, gaps[2]) == block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::pause_defence) == block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    CHECK(player.summary().phase == block::Phase::defence);
    player.run(2);
    CHECK(player.summary().walls == 2);
    CHECK(player.summary().walls_used == 2);
}

TEST_CASE("every wall type and every unit type has its own budget") {
    Player player(Setup{.seed = 3, .wood_walls = 2.0, .gunners = 2.0, .brick_walls = 1.0, .rocketeers = 1.0});
    const CityMap& city = player.city();
    const std::vector<Cell> gaps = street_gap_cells(city);
    const std::vector<Cell> roofs = cells_of_kind(city, CellKind::building);
    REQUIRE(gaps.size() > 30);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[0]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[10]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[20]) == block::CommandResult::no_budget);
    CHECK(player.send(block::CommandKind::place_brick_wall, gaps[20]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_brick_wall, gaps[30]) == block::CommandResult::no_budget);
    CHECK(player.send(block::CommandKind::place_gunner, roofs[0]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_rocketeer, roofs[1]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_rocketeer, roofs[3]) == block::CommandResult::no_budget);
    CHECK(player.send(block::CommandKind::place_gunner, roofs[1]) == block::CommandResult::occupied);
    CHECK(player.send(block::CommandKind::place_gunner, Cell{city.plaza.x, city.plaza.y}) ==
          block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_gunner, roofs[2]) == block::CommandResult::no_budget);
    CHECK(player.send(block::CommandKind::place_gunner, Cell{city.core.x, city.core.y}) ==
          block::CommandResult::no_budget);
    CHECK(player.send(block::CommandKind::remove_wall, gaps[0]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_wood_wall, gaps[30]) == block::CommandResult::accepted);
    player.run(1);
    const block::Summary summary = player.summary();
    CHECK(summary.walls == 3);
    CHECK(summary.walls_used == 3);
    CHECK(summary.walls_used_by_kind[block::wood_wall_kind] == 2);
    CHECK(summary.walls_used_by_kind[block::brick_wall_kind] == 1);
    CHECK(summary.wall_budget_by_kind[block::wood_wall_kind] == 2);
    CHECK(summary.wall_budget_by_kind[block::brick_wall_kind] == 1);
    CHECK(summary.units == 3);
    CHECK(summary.units_used == 3);
    CHECK(summary.units_used_by_kind[block::gunner_kind] == 2);
    CHECK(summary.units_used_by_kind[block::rocketeer_kind] == 1);
    CHECK(summary.units_by_kind[block::gunner_kind] == 2);
    CHECK(summary.units_by_kind[block::rocketeer_kind] == 1);
    std::uint32_t rooftop_units = 0;
    for (const block::UnitView& unit : block::units_of(player.simulation())) {
        rooftop_units += unit.rooftop ? 1U : 0U;
    }
    CHECK(rooftop_units == 2);
}

TEST_CASE("units cannot stand on the core or the border") {
    Player player(Setup{.seed = 2});
    const CityMap& city = player.city();
    CHECK(player.send(block::CommandKind::place_gunner, Cell{city.core.x, city.core.y}) ==
          block::CommandResult::outside);
    CHECK(player.send(block::CommandKind::place_gunner, Cell{0, 0}) == block::CommandResult::outside);
    CHECK(player.send(block::CommandKind::place_rocketeer, Cell{4095, 0}) == block::CommandResult::outside);
    CHECK(player.summary().units_used == 0);
}

TEST_CASE("walls may close the only entrance and spawn points stay in the field") {
    for (const std::uint64_t seed : {1ULL, 2ULL, 3ULL}) {
        INFO("seed " << seed);
        Player player(Setup{.seed = seed});
        const CityMap& city = player.city();
        REQUIRE(city.entrances.size() == 1);
        const CellRect& entrance = city.entrances[0];
        const block::PlayerCommand last_cell{block::CommandKind::place_wood_wall, entrance.x,
                                             entrance.y + entrance.height - 1, 0, 0, 0};
        CHECK(player.fill_cells(CellRect{entrance.x, entrance.y, 1, entrance.height - 1},
                                block::CommandKind::place_wood_wall) == block::CommandResult::accepted);
        CHECK(block::preview_order(player.simulation(), last_cell).result == block::CommandResult::accepted);
        CHECK(player.send(block::CommandKind::place_wood_wall, Cell{last_cell.x, last_cell.y}) ==
              block::CommandResult::accepted);
        player.run(1);
        CHECK(player.summary().walls == entrance.height);
        const std::vector<std::uint8_t> cells = block::flow_cells_of(player.simulation());
        for (const block::GateInfo& gate : city.gates) {
            CHECK((cells[city.index_of(gate.cells.x, gate.cells.y)] & block::flow_direction_mask) != 0);
            CHECK(gate_path_meets_a_wall(city, cells, gate));
        }
        const Cell beside_the_rampart{city.rampart.x - 1, city.rows / 4};
        const Cell in_the_colony{city.rampart.x + city.rampart.width, city.rows / 4};
        const Cell in_the_field{city.rampart.x - 1 - block::spawn_area_reach, city.rows / 4};
        CHECK(player.send(block::CommandKind::place_spawn, beside_the_rampart) == block::CommandResult::outside);
        CHECK(player.send(block::CommandKind::place_spawn, in_the_colony) == block::CommandResult::outside);
        CHECK(block::preview_order(player.simulation(),
                                   block::PlayerCommand{block::CommandKind::place_spawn, in_the_colony.x,
                                                        in_the_colony.y, 0, 0, 0})
                  .result == block::CommandResult::outside);
        CHECK(player.send(block::CommandKind::place_spawn, in_the_field) == block::CommandResult::accepted);
    }
}

TEST_CASE("units move at any time and a move during the defence costs a redeploy delay") {
    Player player(Setup{.seed = 4});
    const CityMap& city = player.city();
    const std::vector<Cell> roofs = cells_of_kind(city, CellKind::building);
    const Cell road{city.plaza.x, city.plaza.y};
    const Cell other_road{city.plaza.x + 2, city.plaza.y};
    CHECK(player.send(block::CommandKind::place_gunner, roofs[0]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_rocketeer, road) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::move_unit, roofs[5], roofs[0]) == block::CommandResult::accepted);
    player.run(1);
    std::vector<block::UnitView> units = block::units_of(player.simulation());
    REQUIRE(units.size() == 2);
    for (const block::UnitView& unit : units) {
        CHECK(unit.redeploy == 0);
    }
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::move_unit, roofs[9], roofs[0]) == block::CommandResult::nothing_there);
    CHECK(player.send(block::CommandKind::move_unit, road, roofs[5]) == block::CommandResult::occupied);
    CHECK(player.send(block::CommandKind::move_unit, Cell{city.core.x, city.core.y}, roofs[5]) ==
          block::CommandResult::outside);
    CHECK(player.send(block::CommandKind::move_unit, roofs[9], roofs[5]) == block::CommandResult::accepted);
    units = block::units_of(player.simulation());
    std::uint32_t redeploying = 0;
    for (const block::UnitView& unit : units) {
        if (unit.kind == block::gunner_kind) {
            CHECK(unit.x == roofs[9].x);
            CHECK(unit.y == roofs[9].y);
            CHECK(unit.redeploy == block::redeploy_ticks - 1);
            ++redeploying;
        } else {
            CHECK(unit.redeploy == 0);
        }
    }
    CHECK(redeploying == 1);
    player.run(block::redeploy_ticks - 1);
    for (const block::UnitView& unit : block::units_of(player.simulation())) {
        CHECK(unit.redeploy == 0);
    }
    CHECK(player.send(block::CommandKind::move_unit, roofs[12], road) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::move_unit, other_road, roofs[9]) == block::CommandResult::accepted);
    player.run(1);
    for (const block::UnitView& unit : block::units_of(player.simulation())) {
        CHECK(unit.rooftop == (unit.kind == block::rocketeer_kind));
    }
    const std::vector<std::uint8_t> cells = block::flow_cells_of(player.simulation());
    CHECK((cells[city.index_of(road.x, road.y)] & block::cell_unit) == 0);
    CHECK((cells[city.index_of(other_road.x, other_road.y)] & block::cell_unit) != 0);
    CHECK((cells[city.index_of(roofs[12].x, roofs[12].y)] & block::cell_unit) != 0);
    CHECK((cells[city.index_of(roofs[0].x, roofs[0].y)] & block::cell_unit) == 0);
}

TEST_CASE("without defenders the core falls within a bounded number of ticks and the run then freezes") {
    for (const std::uint64_t seed : {1ULL, 2ULL}) {
        INFO("seed " << seed);
        Player player(Setup{.seed = seed});
        player.run(30);
        CHECK(player.summary().walkers == 0);
        CHECK(player.summary().defence_ticks == 0);
        CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
        player.run(240);
        block::Summary summary = player.summary();
        CHECK(summary.walkers > 0);
        CHECK(summary.spawned == summary.walkers + summary.breaches);
        std::uint64_t ticks = 0;
        while (ticks < 12000 && player.summary().phase != block::Phase::defeat) {
            player.run(60);
            ticks += 60;
        }
        const block::Summary fallen = player.summary();
        REQUIRE(fallen.phase == block::Phase::defeat);
        CHECK(fallen.core_health == 0);
        CHECK(fallen.breaches > 0);
        CHECK(fallen.kills == 0);
        CHECK(fallen.peak_walkers >= fallen.walkers);
        player.run(120);
        const block::Summary later = player.summary();
        CHECK(later.defence_ticks == fallen.defence_ticks);
        CHECK(later.walkers == fallen.walkers);
        CHECK(later.spawned == fallen.spawned);
        CHECK(later.breaches == fallen.breaches);
        CHECK(player.send(block::CommandKind::move_unit, Cell{1, 1}, Cell{2, 2}) == block::CommandResult::wrong_phase);
    }
}

TEST_CASE("the wall and unit budgets grow with a held horde above 200000 walkers") {
    CHECK(block::scaled_budget(8, 0) == 8);
    CHECK(block::scaled_budget(8, 50000) == 8);
    CHECK(block::scaled_budget(8, 200000) == 8);
    CHECK(block::scaled_budget(8, 300000) == 12);
    CHECK(block::scaled_budget(8, 400000) == 16);
    CHECK(block::scaled_budget(8, 500000) == 20);
    CHECK(block::scaled_budget(8, 1000000) == 40);
    CHECK(std::is_sorted(block::horde_sizes.begin(), block::horde_sizes.end()));
    CHECK(block::horde_sizes.front() == block::walkers_per_budget);
    CHECK(block::horde_sizes.back() == block::maximum_stress_walkers);
    strata::sim::SceneConfig config;
    const block::BlockParameters game = block::parameters_from_config(config);
    CHECK(game.stress_walkers == 0);
    CHECK(game.city.map_cells == 192);
    CHECK(game.wall_budget == std::array<std::uint32_t, block::wall_kind_count>{32, 16});
    CHECK(game.unit_budget == std::array<std::uint32_t, block::unit_kind_count>{8, 4});
    config.entity_count = 200000;
    const block::BlockParameters smallest = block::parameters_from_config(config);
    CHECK(smallest.city.map_cells == 448);
    CHECK(smallest.wall_budget == game.wall_budget);
    CHECK(smallest.unit_budget == game.unit_budget);
    config.entity_count = 1000000;
    const block::BlockParameters largest = block::parameters_from_config(config);
    CHECK(largest.stress_walkers == 1000000);
    CHECK(largest.city.map_cells == 1024);
    CHECK(largest.wall_budget == std::array<std::uint32_t, block::wall_kind_count>{160, 80});
    CHECK(largest.unit_budget == std::array<std::uint32_t, block::unit_kind_count>{40, 20});
    config.entity_count = 3000000;
    CHECK(block::parameters_from_config(config).stress_walkers == block::maximum_stress_walkers);
}

TEST_CASE("the scripted plan spends a scaled budget and packs its orders so the start hardly moves") {
    const auto plan_for = [](std::uint32_t stress_walkers) {
        strata::sim::SceneConfig config;
        config.entity_count = stress_walkers;
        block::BlockParameters parameters = block::parameters_from_config(config);
        parameters.city.map_cells = 192;
        const CityMap city = block::generate_city(1, parameters.city);
        FlowField field;
        field.load_static_flags(city);
        field.rebuild(FlowCosts{});
        return block::make_scripted_plan(city, field, parameters);
    };
    const auto count_of = [](const std::vector<block::ScriptedCommand>& plan, block::CommandKind kind) {
        return std::count_if(plan.begin(), plan.end(),
                             [kind](const block::ScriptedCommand& entry) { return entry.command.kind == kind; });
    };
    const auto start_of = [](const std::vector<block::ScriptedCommand>& plan) {
        const auto start = std::find_if(plan.begin(), plan.end(), [](const block::ScriptedCommand& entry) {
            return entry.command.kind == block::CommandKind::start_defence;
        });
        REQUIRE(start != plan.end());
        return start->tick;
    };
    const std::vector<block::ScriptedCommand> game = plan_for(0);
    const std::vector<block::ScriptedCommand> large = plan_for(1000000);
    CHECK(count_of(game, block::CommandKind::place_gunner) == 8);
    CHECK(count_of(game, block::CommandKind::place_rocketeer) == 4);
    CHECK(count_of(large, block::CommandKind::place_gunner) == 40);
    CHECK(count_of(large, block::CommandKind::place_rocketeer) == 20);
    const auto walls_of_plan = [&count_of](const std::vector<block::ScriptedCommand>& plan) {
        return count_of(plan, block::CommandKind::place_wood_wall) +
               count_of(plan, block::CommandKind::place_brick_wall);
    };
    CHECK(walls_of_plan(game) == 12);
    CHECK(walls_of_plan(large) >= walls_of_plan(game) + 8);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sites;
    for (std::size_t index = 0; index < large.size(); ++index) {
        const block::ScriptedCommand& entry = large[index];
        if (entry.command.kind == block::CommandKind::start_defence) {
            break;
        }
        if (index > 0) {
            CHECK(entry.tick > large[index - 1].tick);
        }
        sites.emplace_back(entry.command.x, entry.command.y);
    }
    std::sort(sites.begin(), sites.end());
    CHECK(std::adjacent_find(sites.begin(), sites.end()) == sites.end());
    CHECK(start_of(game) == block::script_first_tick + 24 * block::script_order_interval + block::script_start_delay);
    CHECK(start_of(large) <= block::script_first_tick +
                                 (block::script_paced_orders + 1) * block::script_order_interval +
                                 block::script_start_delay);
}

TEST_CASE("a held horde pours in from the west edge until the count is reached and leaves the core intact") {
    Player player(Setup{.seed = 4, .stress_walkers = 3000});
    const CityMap& city = player.city();
    CHECK(player.summary().walkers == 0);
    player.run(30);
    CHECK(player.summary().walkers == 0);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    player.run(20);
    const block::Summary arriving = player.summary();
    CHECK(arriving.walkers > 0);
    CHECK(arriving.walkers < 3000);
    CHECK(arriving.spawned == arriving.walkers);
    strata::sim::DrawList list;
    block::collect_draw_list(player.simulation(), list);
    std::uint32_t seen = 0;
    for (std::size_t index = list.fixed_count; index < list.items.size(); ++index) {
        if (is_walker_item(list.items[index])) {
            ++seen;
            const bool in_a_yard =
                std::any_of(city.gates.begin(), city.gates.end(), [&](const block::GateInfo& gate) {
                    return in_gate_yard(gate, list.items[index].x, list.items[index].y, 8.0F);
                });
            CHECK(in_a_yard);
        }
    }
    CHECK(seen == arriving.walkers);
    std::uint64_t ticks = 20;
    while (ticks < 600 && player.summary().walkers < 3000) {
        player.run(10);
        ticks += 10;
    }
    INFO("full after " << ticks << " ticks");
    CHECK(player.summary().walkers == 3000);
    CHECK(player.summary().spawned == 3000);
    CHECK(player.summary().breaches == 0);
    player.run(2400);
    const block::Summary summary = player.summary();
    CHECK(summary.breaches > 0);
    CHECK(summary.core_health == block::core_full_health);
    CHECK(summary.walkers <= 3000);
    CHECK(summary.walkers >= 2900);
    CHECK(summary.spawned == summary.walkers + summary.breaches);
}

TEST_CASE("a new game with a held horde empties the map and the gates pour the horde back in") {
    Player player(Setup{.seed = 4, .stress_walkers = 3000, .autoplay = true});
    player.run(600);
    REQUIRE(player.summary().phase == block::Phase::defence);
    REQUIRE(player.summary().units > 0);
    REQUIRE(player.summary().walkers >= 2990);
    const block::Summary fought = player.summary();
    strata::sim::queue_component_edit(
        player.state(),
        block::command_edit(block::encode_command(block::PlayerCommand{
            block::CommandKind::new_game, 0, 0, 0, 0,
            (block::decode_command(block::control_bits(player.simulation())).serial + 1) %
                block::command_serial_modulus})));
    player.run(2);
    const block::Summary fresh = player.summary();
    CHECK(fresh.phase == block::Phase::build);
    CHECK_FALSE(fresh.autoplay);
    CHECK(fresh.walkers == 0);
    CHECK(fresh.units == 0);
    CHECK(fresh.walls == 0);
    CHECK(fresh.spawned == 0);
    CHECK(fresh.wall_budget == fought.wall_budget);
    CHECK(fresh.unit_budget == fought.unit_budget);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    player.run(120);
    CHECK(player.summary().walkers == 3000);
}

TEST_CASE("gunners and rocketeers kill walkers and every walker is accounted for") {
    Player player(Setup{.seed = 6, .stress_walkers = 2500});
    const CityMap& city = player.city();
    for (const Cell post : rampart_posts(city, 0, 0, 8)) {
        CHECK(player.send(block::CommandKind::place_gunner, post) == block::CommandResult::accepted);
    }
    for (const Cell post : rampart_posts(city, 1, 4, 4)) {
        CHECK(player.send(block::CommandKind::place_rocketeer, post) == block::CommandResult::accepted);
    }
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    player.run(1800);
    const block::Summary summary = player.summary();
    CHECK(summary.shots > 100);
    CHECK(summary.rockets_fired > 4);
    CHECK(summary.kills > 50);
    CHECK(summary.spawned == summary.walkers + summary.breaches + summary.kills);
    CHECK(summary.units == 12);
    for (const block::UnitView& unit : block::units_of(player.simulation())) {
        CHECK(unit.rooftop);
        CHECK(unit.health == block::unit_definitions[unit.kind].health);
    }
}

TEST_CASE("a rocketeer aims at the densest crowd in its range and leads it by its speed") {
    const block::UnitDefinition& rocketeer = block::unit_definitions[block::rocketeer_kind];
    block::HordeFrame frame(strata::sim::fit_grid_config(strata::core::Vec2{0.0F, 0.0F},
                                                         strata::core::Vec2{256.0F, 256.0F}, block::horde_grid_cell));
    const strata::core::Vec2 origin{128.0F, 128.0F};
    const auto add = [&frame](float x, float y, float vx, float vy) {
        frame.positions.push_back(strata::core::Vec2{x, y});
        frame.velocities.push_back(strata::core::Vec2{vx, vy});
    };
    add(132.0F, 150.0F, 0.0F, 0.0F);
    add(131.0F, 132.0F, 0.0F, 0.0F);
    for (int walker = 0; walker < 24; ++walker) {
        add(170.0F + static_cast<float>(walker % 6), 100.0F + static_cast<float>(walker / 6), 3.0F, -1.0F);
    }
    for (int walker = 0; walker < 9; ++walker) {
        add(90.0F + static_cast<float>(walker % 3), 170.0F + static_cast<float>(walker / 3), 0.0F, 0.0F);
    }
    for (int walker = 0; walker < 40; ++walker) {
        add(128.0F + 90.0F + static_cast<float>(walker % 8), 128.0F + static_cast<float>(walker / 8), 0.0F, 0.0F);
    }
    frame.grid.build(frame.positions);
    std::vector<block::CrowdBin> bins;
    const block::CrowdAim aim = block::densest_crowd(frame, rocketeer, origin, bins);
    CHECK(aim.walkers == 24);
    CHECK(aim.point.x > 168.0F);
    CHECK(aim.point.x < 178.0F);
    CHECK(aim.point.y > 98.0F);
    CHECK(aim.point.y < 106.0F);
    CHECK(aim.velocity.x == 3.0F);
    CHECK(aim.velocity.y == -1.0F);
    const block::Rocket rocket = block::launch_rocket(origin, aim.point, aim.velocity, rocketeer, block::rocketeer_kind);
    CHECK(rocket.target_x > aim.point.x);
    CHECK(rocket.target_y < aim.point.y);
    block::HordeFrame empty(strata::sim::fit_grid_config(strata::core::Vec2{0.0F, 0.0F},
                                                         strata::core::Vec2{256.0F, 256.0F}, block::horde_grid_cell));
    empty.positions.push_back(strata::core::Vec2{131.0F, 132.0F});
    empty.velocities.push_back(strata::core::Vec2{0.0F, 0.0F});
    empty.grid.build(empty.positions);
    CHECK(block::densest_crowd(empty, rocketeer, origin, bins).walkers == 0);
}

TEST_CASE("a redeploying gunner holds its fire until the delay has passed") {
    Player player(Setup{.seed = 6, .stress_walkers = 2500});
    const std::vector<Cell> posts = rampart_posts(player.city(), 0, 0, 2);
    CHECK(player.send(block::CommandKind::place_gunner, posts[0]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    std::uint64_t ticks = 0;
    while (ticks < 2400 && player.summary().shots == 0) {
        player.run(30);
        ticks += 30;
    }
    player.run(120);
    const std::uint64_t before = player.summary().shots;
    REQUIRE(before > 0);
    CHECK(player.send(block::CommandKind::move_unit, posts[1], posts[0]) == block::CommandResult::accepted);
    const std::uint64_t at_move = player.summary().shots;
    player.run(block::redeploy_ticks - 2);
    CHECK(player.summary().shots == at_move);
    player.run(360);
    CHECK(player.summary().shots > at_move);
}

TEST_CASE("walkers break the walls that close the only entrance and nobody passes before the first falls") {
    Player player(Setup{.seed = 1, .gates = 3.0});
    const CityMap& city = player.city();
    const CellRect barricade = outer_column(city.entrances[0]);
    CHECK(player.fill_cells(barricade, block::CommandKind::place_wood_wall) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    player.run(2);
    const std::uint32_t rebuilds = player.summary().flow_rebuilds;
    CHECK(player.summary().walls == barricade.height);
    std::uint64_t ticks = 0;
    while (ticks < 9000 && player.summary().walls == barricade.height &&
           player.summary().phase == block::Phase::defence) {
        CHECK(player.summary().breaches == 0);
        player.run(60);
        ticks += 60;
    }
    const block::Summary summary = player.summary();
    INFO("ticks " << ticks << " peak pressing " << summary.peak_pressing);
    CHECK(summary.walls < barricade.height);
    CHECK(summary.walls_used == barricade.height);
    CHECK(summary.flow_rebuilds > rebuilds);
    CHECK(summary.peak_pressing >= 4);
    const std::vector<std::uint8_t> cells = block::flow_cells_of(player.simulation());
    std::uint32_t standing = 0;
    for (std::uint32_t y = barricade.y; y < barricade.y + barricade.height; ++y) {
        standing += (cells[city.index_of(barricade.x, y)] & block::cell_wall) != 0 ? 1U : 0U;
    }
    CHECK(standing == summary.walls);
}

TEST_CASE("units on the road can be destroyed and units on a roof cannot") {
    Player player(Setup{.seed = 1, .gates = 3.0, .rocketeers = 5.0});
    const CityMap& city = player.city();
    const CellRect post = outer_column(city.entrances[0]);
    CHECK(player.fill_cells(post, block::CommandKind::place_rocketeer) == block::CommandResult::accepted);
    const std::vector<Cell> roofs = cells_of_kind(city, CellKind::building);
    CHECK(player.send(block::CommandKind::place_rocketeer, roofs[0]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    std::uint64_t ticks = 0;
    while (ticks < 9000 && player.summary().units > 1 && player.summary().phase == block::Phase::defence) {
        player.run(60);
        ticks += 60;
    }
    const std::vector<block::UnitView> units = block::units_of(player.simulation());
    REQUIRE(units.size() == 1);
    CHECK(units[0].rooftop);
    CHECK(units[0].health == block::unit_definitions[block::rocketeer_kind].health);
    CHECK(player.summary().units_used == post.height + 1);
}

TEST_CASE("a paused defence stands still, takes placements and resumes where it stopped") {
    Player player(Setup{.seed = 2});
    const CityMap& city = player.city();
    const std::vector<Cell> roofs = cells_of_kind(city, CellKind::building);
    REQUIRE(player.send(block::CommandKind::place_gunner, roofs[0]) == block::CommandResult::accepted);
    REQUIRE(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    REQUIRE(player.send(block::CommandKind::call_horde) == block::CommandResult::accepted);
    player.run(400);
    REQUIRE(player.summary().walkers > 200);
    REQUIRE(player.send(block::CommandKind::pause_defence) == block::CommandResult::accepted);
    const block::Summary frozen = player.summary();
    strata::sim::DrawList before;
    block::collect_draw_list(player.simulation(), before);
    player.run(300);
    const block::Summary later = player.summary();
    strata::sim::DrawList after;
    block::collect_draw_list(player.simulation(), after);
    CHECK(later.phase == block::Phase::paused);
    CHECK(later.defence_ticks == frozen.defence_ticks);
    CHECK(later.walkers == frozen.walkers);
    CHECK(later.spawned == frozen.spawned);
    CHECK(later.kills == frozen.kills);
    CHECK(later.breaches == frozen.breaches);
    CHECK(later.core_health == frozen.core_health);
    CHECK(later.rockets == frozen.rockets);
    CHECK(later.shots == frozen.shots);
    REQUIRE(after.items.size() == before.items.size());
    std::size_t moved = 0;
    for (std::size_t index = 0; index < after.items.size(); ++index) {
        moved += after.items[index].x != before.items[index].x || after.items[index].y != before.items[index].y ? 1U : 0U;
    }
    CHECK(moved == 0);
    CHECK(player.send(block::CommandKind::call_horde) == block::CommandResult::wrong_phase);
    strata::sim::DrawList walkers;
    block::collect_draw_list(player.simulation(), walkers);
    Cell crowded{};
    bool found = false;
    for (std::size_t index = walkers.fixed_count; index < walkers.items.size() && !found; ++index) {
        if (is_walker_item(walkers.items[index])) {
            crowded = Cell{static_cast<std::uint32_t>(walkers.items[index].x / block::cell_size),
                           static_cast<std::uint32_t>(walkers.items[index].y / block::cell_size)};
            found = city.at(crowded.x, crowded.y) == CellKind::road || city.at(crowded.x, crowded.y) == CellKind::plaza;
        }
    }
    REQUIRE(found);
    CHECK(player.send(block::CommandKind::place_wood_wall, crowded) == block::CommandResult::walkers_there);
    CHECK(player.send(block::CommandKind::place_gunner, crowded) == block::CommandResult::walkers_there);
    CHECK(player.send(block::CommandKind::place_rocketeer, roofs[1]) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::move_unit, roofs[5], roofs[0]) == block::CommandResult::accepted);
    for (const block::UnitView& unit : block::units_of(player.simulation())) {
        CHECK(unit.redeploy == (unit.kind == block::gunner_kind ? block::redeploy_ticks : 0U));
    }
    player.run(200);
    for (const block::UnitView& unit : block::units_of(player.simulation())) {
        CHECK(unit.redeploy == (unit.kind == block::gunner_kind ? block::redeploy_ticks : 0U));
    }
    REQUIRE(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    player.run(60);
    CHECK(player.summary().phase == block::Phase::defence);
    CHECK(player.summary().defence_ticks == frozen.defence_ticks + 61);
    Player scripted(Setup{.seed = 2, .autoplay = true});
    while (scripted.summary().phase == block::Phase::build) {
        scripted.run(1);
    }
    CHECK(scripted.send(block::CommandKind::pause_defence) == block::CommandResult::wrong_phase);
}

TEST_CASE("a called horde queues the same number of walkers at every gate and only while the defence runs") {
    Player called(Setup{});
    Player plain(Setup{});
    CHECK(called.send(block::CommandKind::call_horde) == block::CommandResult::wrong_phase);
    plain.run(1);
    CHECK(called.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    CHECK(plain.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    CHECK(called.send(block::CommandKind::call_horde) == block::CommandResult::accepted);
    plain.run(1);
    called.run(300);
    plain.run(300);
    REQUIRE(called.summary().phase == block::Phase::defence);
    REQUIRE(plain.summary().phase == block::Phase::defence);
    const std::uint64_t gates = called.city().gates.size();
    CHECK(called.summary().spawned == plain.summary().spawned + block::horde_call_per_gate * gates);
    CHECK(called.summary().breaches == 0);
}

TEST_CASE("calling hordes stops at the walker limit and is refused while a stress population is held") {
    Player player(Setup{});
    REQUIRE(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    std::uint32_t accepted = 0;
    block::CommandResult last = block::CommandResult::none;
    for (std::uint32_t call = 0; call < 30 && last != block::CommandResult::at_limit; ++call) {
        last = player.send(block::CommandKind::call_horde);
        accepted += last == block::CommandResult::accepted ? 1U : 0U;
    }
    CHECK(last == block::CommandResult::at_limit);
    CHECK(accepted >= 15);
    CHECK(accepted * block::horde_call_per_gate * player.city().gates.size() <= block::horde_walker_limit);
    Setup stress;
    stress.stress_walkers = 2000;
    Player crowd(stress);
    crowd.send(block::CommandKind::start_defence);
    crowd.run(30);
    REQUIRE(crowd.summary().phase == block::Phase::defence);
    CHECK(crowd.send(block::CommandKind::call_horde) == block::CommandResult::at_limit);
}

TEST_CASE("the scripted defence places its layout through recorded inputs and ends in defeat") {
    Player player(Setup{.seed = 1, .autoplay = true});
    const std::span<const block::ScriptedCommand> plan = block::scripted_plan_of(player.simulation());
    REQUIRE(plan.size() > 8);
    std::uint64_t start_tick = 0;
    std::uint32_t moves = 0;
    for (std::size_t index = 0; index < plan.size(); ++index) {
        if (index > 0) {
            CHECK(plan[index].tick > plan[index - 1].tick);
        }
        if (plan[index].command.kind == block::CommandKind::start_defence) {
            start_tick = plan[index].tick;
        }
        moves += plan[index].command.kind == block::CommandKind::move_unit ? 1U : 0U;
    }
    REQUIRE(start_tick > 0);
    CHECK(moves >= 2);
    CHECK(player.summary().autoplay);
    player.run(start_tick + 2);
    block::Summary summary = player.summary();
    CHECK(summary.phase == block::Phase::defence);
    CHECK(summary.walls > 0);
    CHECK(summary.units == summary.units_used);
    CHECK(summary.units >= 8);
    CHECK(summary.units_by_kind[block::rocketeer_kind] >= 2);
    CHECK(summary.commands_accepted >= summary.walls + summary.units + 1);
    std::uint64_t ticks = start_tick + 2;
    while (ticks < 40000 && player.summary().phase != block::Phase::defeat) {
        player.run(120);
        ticks += 120;
    }
    summary = player.summary();
    INFO("defence ticks " << summary.defence_ticks);
    REQUIRE(summary.phase == block::Phase::defeat);
    CHECK(summary.kills > 100);
    CHECK(summary.shots > summary.kills);
    CHECK(summary.rockets_fired > 10);
    CHECK(summary.spawned == summary.walkers + summary.breaches + summary.kills);
    CHECK(summary.defence_ticks > 1800);
}

TEST_CASE("the scripted defence lays its orders one at a time and bars the entrance on the road of every gate") {
    for (const std::uint64_t seed : {1ULL, 2ULL, 3ULL}) {
        Defence defence(seed);
        const std::span<const block::ScriptedCommand> plan = block::scripted_plan_of(defence.simulation());
        REQUIRE(plan.size() > 8);
        const auto lays_a_wall = [](const block::ScriptedCommand& entry) {
            return entry.command.kind == block::CommandKind::place_wood_wall ||
                   entry.command.kind == block::CommandKind::place_brick_wall;
        };
        std::uint32_t walls = lays_a_wall(plan[0]) ? 1U : 0U;
        for (std::size_t index = 1; index < plan.size(); ++index) {
            if (plan[index].command.kind == block::CommandKind::start_defence) {
                CHECK(plan[index].tick == plan[index - 1].tick + block::script_order_interval + block::script_start_delay);
                break;
            }
            CHECK(plan[index].tick == plan[index - 1].tick + block::script_order_interval);
            walls += lays_a_wall(plan[index]) ? 1U : 0U;
        }
        defence.run_until_defence();
        const block::Summary summary = defence.summary();
        CHECK(summary.commands_rejected == 0);
        const CellRect& entrance = defence.city().entrances[0];
        CHECK(walls > entrance.width * entrance.height);
        CHECK(summary.walls == walls);
        CHECK(summary.walls_used_by_kind[block::wood_wall_kind] > 0);
        CHECK(summary.walls_used_by_kind[block::brick_wall_kind] > 0);
        const std::vector<std::uint8_t> cells = block::flow_cells_of(defence.simulation());
        for (std::size_t gate = 0; gate < defence.city().gates.size(); ++gate) {
            INFO("seed " << seed << " gate " << gate);
            CHECK(gate_path_meets_a_wall(defence.city(), cells, defence.city().gates[gate]));
        }
        for (std::uint32_t y = entrance.y; y < entrance.y + entrance.height; ++y) {
            for (std::uint32_t x = entrance.x; x < entrance.x + entrance.width; ++x) {
                CHECK((cells[defence.city().index_of(x, y)] & block::cell_wall) != 0);
            }
        }
        for (const block::UnitView& unit : block::units_of(defence.simulation())) {
            const bool on_the_rampart = block::rect_holds(defence.city().rampart, unit.x, unit.y);
            CHECK(unit.rooftop == on_the_rampart);
        }
    }
}

TEST_CASE("a called horde gathers behind a barricade without collapsing into it and the wall falls in the end") {
    Player defence(Setup{.seed = 1});
    REQUIRE(defence.fill_cells(outer_column(defence.city().entrances[0]), block::CommandKind::place_wood_wall) ==
            block::CommandResult::accepted);
    REQUIRE(defence.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    REQUIRE(defence.send(block::CommandKind::call_horde) == block::CommandResult::accepted);
    const std::vector<block::WallView> walls = block::walls_of(defence.simulation());
    REQUIRE_FALSE(walls.empty());
    const std::uint32_t standing = defence.summary().walls;
    std::uint32_t most_pressing = 0;
    Crowd largest;
    std::uint64_t ticks = 0;
    while (ticks < 6000 && defence.summary().walls == standing) {
        defence.run(30);
        ticks += 30;
        most_pressing = std::max(most_pressing, defence.summary().pressing);
        for (const block::WallView& wall : walls) {
            const Crowd crowd = crowd_around(defence.simulation(), wall.cells, 14.0F);
            if (crowd.walkers > largest.walkers) {
                largest = crowd;
            }
        }
    }
    INFO("ticks " << ticks << " pressing " << most_pressing << " crowd " << largest.walkers << " overlaps "
                  << largest.deep_overlaps);
    CHECK(defence.summary().walls < standing);
    CHECK(most_pressing >= 8);
    CHECK(largest.walkers >= 2 * most_pressing);
    CHECK(largest.walkers >= 40);
    CHECK(largest.deep_overlaps * 4 <= largest.walkers);
    CHECK(defence.summary().peak_pressing >= most_pressing);
}

TEST_CASE("a horde held at a closed entrance loses patience walker by walker and goes round to the other") {
    const auto held_horde = [](double patience) {
        Setup setup;
        setup.seed = 1;
        setup.map_cells = 192;
        setup.patience = patience;
        setup.entrances = 2.0;
        auto player = std::make_unique<Player>(setup);
        REQUIRE(player->city().entrances.size() == 2);
        REQUIRE(player->fill_cells(player->city().entrances[0], block::CommandKind::place_brick_wall) ==
                block::CommandResult::accepted);
        REQUIRE(player->send(block::CommandKind::start_defence) == block::CommandResult::accepted);
        REQUIRE(player->send(block::CommandKind::call_horde) == block::CommandResult::accepted);
        return player;
    };
    const std::unique_ptr<Player> patient = held_horde(0.0);
    const std::unique_ptr<Player> restless = held_horde(20.0);
    const std::uint32_t pieces = restless->summary().walls;
    std::uint32_t first_leavers = 0;
    std::uint64_t first_leaver_tick = 0;
    std::uint32_t most_pressing = 0;
    for (std::uint64_t ticks = 0; ticks < 3300; ticks += 60) {
        patient->run(60);
        restless->run(60);
        const block::Summary summary = restless->summary();
        most_pressing = std::max(most_pressing, summary.pressing);
        if (first_leavers == 0 && summary.going_around > 0) {
            first_leavers = summary.going_around;
            first_leaver_tick = ticks;
        }
        CHECK(patient->summary().going_around == 0);
    }
    const block::Summary stayed = patient->summary();
    const block::Summary left = restless->summary();
    INFO("first leavers " << first_leavers << " at " << first_leaver_tick << ", in the end " << left.going_around
                          << ", breaches " << left.breaches << " against " << stayed.breaches);
    REQUIRE(left.phase == block::Phase::defence);
    CHECK(most_pressing >= 5);
    CHECK(first_leavers >= 1);
    CHECK(first_leavers <= 20);
    CHECK(first_leaver_tick >= 600);
    CHECK(left.going_around >= 5 * first_leavers);
    CHECK(left.going_around >= 60);
    CHECK(left.walls == pieces);
    CHECK(stayed.walls == pieces);
    patient->run(2700);
    restless->run(2700);
    INFO("after the walk round: breaches " << restless->summary().breaches << " against "
                                           << patient->summary().breaches);
    CHECK(restless->summary().breaches > patient->summary().breaches);
}

TEST_CASE("the field march skips an entrance that the flow field has turned away from") {
    const auto closed_entrance = [](double wall_detour) {
        Setup setup;
        setup.seed = 1;
        setup.entrances = 2.0;
        setup.wall_detour = wall_detour;
        setup.patience = 0.0;
        auto player = std::make_unique<Player>(setup);
        const CityMap& city = player->city();
        REQUIRE(player->fill_cells(city.entrances[0], block::CommandKind::place_brick_wall) ==
                block::CommandResult::accepted);
        REQUIRE(player->send(block::CommandKind::start_defence) == block::CommandResult::accepted);
        REQUIRE(player->send(block::CommandKind::call_horde) == block::CommandResult::accepted);
        player->run(900);
        return player;
    };
    const std::unique_ptr<Player> straight = closed_entrance(0.0);
    const std::unique_ptr<Player> bent = closed_entrance(40.0);
    const CityMap& city = bent->city();
    const auto leads_into = [&city](const Player& player, const CellRect& entrance) {
        const std::vector<std::uint8_t> cells = block::flow_cells_of(player.simulation());
        const std::uint32_t direction =
            cells[city.index_of(entrance.x - 1, entrance.y + entrance.height / 2)] & block::flow_direction_mask;
        return block::flow_step_x[direction] == 1;
    };
    CHECK(leads_into(*straight, city.entrances[0]));
    CHECK(leads_into(*straight, city.entrances[1]));
    CHECK_FALSE(leads_into(*bent, city.entrances[0]));
    CHECK(leads_into(*bent, city.entrances[1]));
    INFO("peak pressing " << straight->summary().peak_pressing << " against " << bent->summary().peak_pressing
                          << ", breaches " << straight->summary().breaches << " against "
                          << bent->summary().breaches);
    CHECK(straight->summary().peak_pressing >= 4);
    CHECK(bent->summary().peak_pressing == 0);
    CHECK(bent->summary().breaches > straight->summary().breaches);
    CHECK(bent->summary().walls == straight->summary().walls);
}

TEST_CASE("without a wall in the way nobody goes around, however crowded the gates and the queues are") {
    Setup setup;
    setup.seed = 2;
    setup.map_cells = 192;
    Player player(setup);
    const std::vector<Cell> plaza = cells_of_kind(player.city(), CellKind::plaza);
    REQUIRE(player.send(block::CommandKind::place_gunner, plaza[0]) == block::CommandResult::accepted);
    REQUIRE(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    for (int call = 0; call < 3; ++call) {
        REQUIRE(player.send(block::CommandKind::call_horde) == block::CommandResult::accepted);
        player.run(30);
    }
    for (std::uint64_t ticks = 0; ticks < 2400 && player.summary().phase == block::Phase::defence; ticks += 120) {
        player.run(120);
        CHECK(player.summary().going_around == 0);
    }
    CHECK(player.summary().walkers > 1500);
}

TEST_CASE("spawn points are placed before the start, at most ten, on free road away from the core") {
    Setup setup;
    setup.seed = 1;
    setup.map_cells = 192;
    Player player(setup);
    const CityMap& city = player.city();
    std::vector<Cell> sites;
    for (std::uint32_t y = 6; y + 6 < city.rows && sites.size() < 14; y += 13) {
        for (std::uint32_t x = 6; x + 6 < city.columns && sites.size() < 14; x += 1) {
            const block::OrderPreview preview = block::preview_order(
                player.simulation(), block::PlayerCommand{block::CommandKind::place_spawn, x, y, 0, 0, 0});
            if (preview.result == block::CommandResult::accepted) {
                sites.push_back(Cell{x, y});
                x += 17;
            }
        }
    }
    REQUIRE(sites.size() >= 12);
    CHECK(player.summary().spawn_points == 0);
    CHECK(player.send(block::CommandKind::place_spawn, cells_of_kind(city, CellKind::building)[0]) ==
          block::CommandResult::outside);
    CHECK(player.send(block::CommandKind::place_spawn, Cell{city.plaza.x, city.plaza.y}) ==
          block::CommandResult::too_close);
    CHECK(player.send(block::CommandKind::remove_spawn, sites[0]) == block::CommandResult::nothing_there);
    for (std::uint32_t index = 0; index < block::spawn_point_limit; ++index) {
        INFO("spawn point " << index);
        CHECK(player.send(block::CommandKind::place_spawn, sites[index]) == block::CommandResult::accepted);
    }
    player.run(1);
    CHECK(player.summary().spawn_points == block::spawn_point_limit);
    CHECK(player.send(block::CommandKind::place_spawn, sites[10]) == block::CommandResult::no_budget);
    const std::vector<CellRect> areas = block::spawn_points_of(player.simulation());
    REQUIRE(areas.size() == block::spawn_point_limit);
    const std::vector<std::uint8_t> opened = block::flow_cells_of(player.simulation());
    for (const CellRect& area : areas) {
        CHECK(area.x + area.width <= city.rampart.x);
        CHECK(area.width == 2 * block::spawn_area_reach + 1);
        CHECK(area.height == 2 * block::spawn_area_reach + 1);
        for (std::uint32_t y = area.y; y < area.y + area.height; ++y) {
            for (std::uint32_t x = area.x; x < area.x + area.width; ++x) {
                const std::uint8_t cell = opened[city.index_of(x, y)];
                CHECK((cell & block::cell_solid) == 0);
                CHECK((cell & block::flow_direction_mask) != 0);
            }
        }
    }
    CHECK(player.send(block::CommandKind::place_spawn, Cell{areas[0].x, areas[0].y}) == block::CommandResult::no_budget);
    CHECK(player.send(block::CommandKind::place_wood_wall, Cell{areas[0].x, areas[0].y}) ==
          block::CommandResult::occupied);
    CHECK(player.send(block::CommandKind::place_gunner, Cell{areas[0].x, areas[0].y}) ==
          block::CommandResult::occupied);
    CHECK(player.send(block::CommandKind::remove_spawn, Cell{areas[0].x, areas[0].y}) ==
          block::CommandResult::accepted);
    player.run(1);
    CHECK(player.summary().spawn_points == block::spawn_point_limit - 1);
    const std::vector<std::uint8_t> closed = block::flow_cells_of(player.simulation());
    for (std::uint32_t y = areas[0].y; y < areas[0].y + areas[0].height; ++y) {
        for (std::uint32_t x = areas[0].x; x < areas[0].x + areas[0].width; ++x) {
            CHECK(((closed[city.index_of(x, y)] & block::cell_solid) != 0) == (city.at(x, y) == CellKind::building));
        }
    }
    CHECK(player.send(block::CommandKind::place_spawn, Cell{areas[1].x, areas[1].y}) == block::CommandResult::occupied);
    CHECK(block::gate_roads_of(player.simulation()).size() == block::spawn_point_limit - 1);
    CHECK(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    CHECK(player.send(block::CommandKind::place_spawn, sites[11]) == block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::remove_spawn, Cell{areas[1].x, areas[1].y}) ==
          block::CommandResult::wrong_phase);
    CHECK(player.send(block::CommandKind::new_game) == block::CommandResult::accepted);
    player.run(1);
    CHECK(player.summary().spawn_points == 0);
    CHECK(block::gate_roads_of(player.simulation()).size() == city.gates.size());
    const std::vector<std::uint8_t> rebuilt = block::flow_cells_of(player.simulation());
    for (std::size_t cell = 0; cell < rebuilt.size(); ++cell) {
        if (static_cast<CellKind>(city.cells[cell]) == CellKind::building) {
            REQUIRE((rebuilt[cell] & block::cell_solid) != 0);
        }
    }
}

TEST_CASE("with spawn points placed the hordes come from them and the gates of the city stay closed") {
    Setup setup;
    setup.seed = 1;
    setup.map_cells = 192;
    Player placed(setup);
    Player plain(setup);
    const CityMap& city = placed.city();
    Cell site{};
    bool found = false;
    for (std::uint32_t y = city.rows / 4; y < city.rows / 2 && !found; ++y) {
        for (std::uint32_t x = city.columns / 4; x < city.columns / 2 && !found; ++x) {
            found = block::preview_order(placed.simulation(),
                                         block::PlayerCommand{block::CommandKind::place_spawn, x, y, 0, 0, 0})
                        .result == block::CommandResult::accepted;
            site = Cell{x, y};
        }
    }
    REQUIRE(found);
    REQUIRE(placed.send(block::CommandKind::place_spawn, site) == block::CommandResult::accepted);
    plain.run(1);
    REQUIRE(placed.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    REQUIRE(plain.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    REQUIRE(placed.send(block::CommandKind::call_horde) == block::CommandResult::accepted);
    REQUIRE(plain.send(block::CommandKind::call_horde) == block::CommandResult::accepted);
    placed.run(200);
    plain.run(200);
    const std::vector<CellRect> areas = block::spawn_points_of(placed.simulation());
    REQUIRE(areas.size() == 1);
    CHECK(placed.summary().spawned >= block::horde_call_per_gate);
    CHECK(placed.summary().spawned < plain.summary().spawned);
    CHECK(plain.summary().spawned >= block::horde_call_per_gate * city.gates.size());
    strata::sim::DrawList list;
    block::collect_draw_list(placed.simulation(), list);
    std::uint32_t walkers = 0;
    std::uint32_t in_a_yard = 0;
    for (std::size_t index = list.fixed_count; index < list.items.size(); ++index) {
        const strata::sim::DrawItem& item = list.items[index];
        if (!is_walker_item(item)) {
            continue;
        }
        ++walkers;
        for (const block::GateInfo& gate : city.gates) {
            in_a_yard += in_gate_yard(gate, item.x, item.y, 0.0F) ? 1U : 0U;
        }
    }
    CHECK(walkers >= block::horde_call_per_gate);
    CHECK(in_a_yard == 0);
}

TEST_CASE("a called horde appears spread over the yard of its gate") {
    Setup setup;
    setup.seed = 1;
    setup.map_cells = 192;
    Player player(setup);
    REQUIRE(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    REQUIRE(player.send(block::CommandKind::call_horde) == block::CommandResult::accepted);
    player.run(2);
    strata::sim::DrawList list;
    block::collect_draw_list(player.simulation(), list);
    const CityMap& city = player.city();
    std::vector<std::uint32_t> in_yard(city.gates.size(), 0);
    std::vector<float> spread_low(city.gates.size(), 1.0e9F);
    std::vector<float> spread_high(city.gates.size(), -1.0e9F);
    std::uint32_t walkers = 0;
    for (std::size_t index = list.fixed_count; index < list.items.size(); ++index) {
        const strata::sim::DrawItem& item = list.items[index];
        if (!is_walker_item(item)) {
            continue;
        }
        ++walkers;
        for (std::size_t gate = 0; gate < city.gates.size(); ++gate) {
            const CellRect& yard = city.gates[gate].yard;
            if (in_gate_yard(city.gates[gate], item.x, item.y, 1.0F)) {
                ++in_yard[gate];
                const bool along_x = yard.width > yard.height;
                spread_low[gate] = std::min(spread_low[gate], along_x ? item.x : item.y);
                spread_high[gate] = std::max(spread_high[gate], along_x ? item.x : item.y);
                break;
            }
        }
    }
    REQUIRE(walkers > 80);
    std::uint32_t placed = 0;
    for (std::size_t gate = 0; gate < city.gates.size(); ++gate) {
        placed += in_yard[gate];
        const block::GateInfo& info = city.gates[gate];
        const float lane = static_cast<float>(std::max(info.cells.width, info.cells.height)) * block::cell_size;
        CHECK(in_yard[gate] > 15);
        CHECK(spread_high[gate] - spread_low[gate] > lane + 4.0F);
    }
    CHECK(placed == walkers);
}

TEST_CASE("a unit that redeploys is drawn on its way from the old site to the new one") {
    Player player(Setup{.seed = 4});
    const std::vector<Cell> roofs = cells_of_kind(player.city(), CellKind::building);
    const Cell from = roofs[0];
    const Cell to = roofs[roofs.size() / 2];
    REQUIRE(player.send(block::CommandKind::place_gunner, from) == block::CommandResult::accepted);
    REQUIRE(player.send(block::CommandKind::start_defence) == block::CommandResult::accepted);
    REQUIRE(player.send(block::CommandKind::move_unit, to, from) == block::CommandResult::accepted);
    player.run(block::redeploy_ticks / 2);
    const std::vector<block::UnitView> units = block::units_of(player.simulation());
    REQUIRE(units.size() == 1);
    CHECK(units[0].from_x == from.x);
    CHECK(units[0].from_y == from.y);
    CHECK(units[0].redeploy > 0);
    const auto center = [](Cell cell) {
        return std::array<float, 2>{(static_cast<float>(cell.x) + 0.5F) * block::cell_size,
                                    (static_cast<float>(cell.y) + 0.5F) * block::cell_size};
    };
    const std::array<float, 2> origin = center(from);
    const std::array<float, 2> destination = center(to);
    const auto travelling = [&](const strata::sim::SceneSimulation& simulation) {
        strata::sim::DrawList list;
        block::collect_draw_list(simulation, list);
        std::uint32_t found = 0;
        for (std::size_t index = list.static_count; index < list.items.size(); ++index) {
            const strata::sim::DrawItem& item = list.items[index];
            const float along_x = destination[0] - origin[0];
            const float along_y = destination[1] - origin[1];
            const float length_squared = along_x * along_x + along_y * along_y;
            const float progress = ((item.x - origin[0]) * along_x + (item.y - origin[1]) * along_y) / length_squared;
            const float off_x = origin[0] + along_x * progress - item.x;
            const float off_y = origin[1] + along_y * progress - item.y;
            if (progress > 0.2F && progress < 0.8F && off_x * off_x + off_y * off_y < 0.01F) {
                ++found;
            }
        }
        return found;
    };
    CHECK(travelling(player.simulation()) >= 1);
    player.run(block::redeploy_ticks);
    CHECK(block::units_of(player.simulation())[0].redeploy == 0);
    CHECK(travelling(player.simulation()) == 0);
}

TEST_CASE("the wall detour parameter decides whether a wall bends the flow field") {
    const auto directions_change = [](double wall_detour) {
        Setup setup;
        setup.seed = 1;
        setup.wall_detour = wall_detour;
        Player player(setup);
        const CityMap& city = player.city();
        const std::vector<std::uint8_t> before = block::flow_cells_of(player.simulation());
        std::vector<Cell> path;
        std::uint32_t x = city.gates[0].cells.x;
        std::uint32_t y = city.gates[0].cells.y;
        while (path.size() < before.size()) {
            const std::uint32_t direction = before[city.index_of(x, y)] & block::flow_direction_mask;
            if (direction == 0) {
                break;
            }
            path.push_back(Cell{x, y});
            x = static_cast<std::uint32_t>(static_cast<std::int64_t>(x) + block::flow_step_x[direction]);
            y = static_cast<std::uint32_t>(static_cast<std::int64_t>(y) + block::flow_step_y[direction]);
        }
        bool placed = false;
        for (std::size_t index = path.size() / 2; index < path.size() && !placed; ++index) {
            placed = player.send(block::CommandKind::place_wood_wall, path[index]) == block::CommandResult::accepted;
        }
        REQUIRE(placed);
        player.run(2);
        const std::vector<std::uint8_t> after = block::flow_cells_of(player.simulation());
        std::uint32_t changed = 0;
        for (std::size_t cell = 0; cell < before.size(); ++cell) {
            changed += (before[cell] & block::flow_direction_mask) != (after[cell] & block::flow_direction_mask) ? 1U : 0U;
        }
        return changed;
    };
    CHECK(directions_change(0.0) == 0);
    CHECK(directions_change(40.0) > 0);
}

TEST_CASE("a new game clears the board, returns to the build phase and stops the script") {
    Player player(Setup{.seed = 1, .autoplay = true});
    player.run(600);
    block::Summary summary = player.summary();
    CHECK(summary.phase == block::Phase::defence);
    CHECK(summary.walkers > 0);
    CHECK(summary.units > 0);
    strata::sim::queue_component_edit(
        player.state(),
        block::command_edit(block::encode_command(block::PlayerCommand{
            block::CommandKind::new_game, 0, 0, 0, 0,
            (block::decode_command(block::control_bits(player.simulation())).serial + 1) %
                block::command_serial_modulus})));
    player.run(2);
    summary = player.summary();
    CHECK(summary.phase == block::Phase::build);
    CHECK_FALSE(summary.autoplay);
    CHECK(summary.walkers == 0);
    CHECK(summary.units == 0);
    CHECK(summary.walls == 0);
    CHECK(summary.rockets == 0);
    CHECK(summary.walls_used == 0);
    CHECK(summary.units_used == 0);
    CHECK(summary.core_health == block::core_full_health);
    CHECK(summary.spawned == 0);
    const std::vector<std::uint8_t> cells = block::flow_cells_of(player.simulation());
    FlowField field;
    field.load_static_flags(player.city());
    field.rebuild(FlowCosts{});
    CHECK(std::equal(cells.begin(), cells.end(), field.cells().begin()));
    player.run(900);
    summary = player.summary();
    CHECK(summary.phase == block::Phase::build);
    CHECK(summary.units == 0);
    CHECK(summary.walkers == 0);
}

TEST_CASE("a recording of the scripted defence replays to the identical hash stream", "[cross_thread]") {
    const std::unique_ptr<strata::jobs::ThreadPool> recorder_pool = make_pool(4);
    const SceneRunSpec spec = small_spec(Setup{.seed = 2, .autoplay = true});
    const strata::sim::Recording recording = strata::sim::record_scene(spec, 1500, recorder_pool.get());
    std::size_t frames_with_edits = 0;
    std::size_t moves = 0;
    for (const strata::sim::InputFrame& frame : recording.frames) {
        frames_with_edits += frame.edits.empty() ? 0U : 1U;
        for (const strata::sim::ComponentEdit& edit : frame.edits) {
            moves += block::decode_command(edit.bits).kind == block::CommandKind::move_unit ? 1U : 0U;
        }
    }
    CHECK(frames_with_edits > 8);
    CHECK(moves >= 2);
    const std::vector<std::byte> bytes = strata::sim::encode_recording(recording);
    const auto decoded = strata::sim::decode_recording(bytes);
    REQUIRE(decoded.has_value());
    for (const std::uint32_t threads : {1U, 8U, 14U}) {
        INFO("threads " << threads);
        const std::unique_ptr<strata::jobs::ThreadPool> pool = make_pool(threads);
        const auto comparison = strata::sim::replay_recording(strata::tests::full_catalog(), *decoded, pool.get());
        REQUIRE(comparison.has_value());
        CHECK_FALSE(comparison->divergence.has_value());
        CHECK(comparison->ticks_compared == 1500);
        CHECK(comparison->final_hash == recording.hashes.back());
    }
}

TEST_CASE("restoring a snapshot and resimulating reaches the original hashes, and a moved unit diverges",
          "[cross_thread]") {
    for (const std::uint32_t threads : {1U, 8U}) {
        INFO("threads " << threads);
        const std::unique_ptr<strata::jobs::ThreadPool> pool = make_pool(threads);
        const SceneRunSpec spec = small_spec(Setup{.seed = 2, .autoplay = true});
        SceneState state = strata::sim::make_scene_state(spec, nullptr);
        state.simulation.reset();
        state.pool = pool.get();
        state.threads = threads;
        state.snapshots.capacity = 96;
        strata::sim::ensure_simulation(*spec.scene, state);
        std::vector<std::uint64_t> hashes{*strata::sim::scene_state_hash(state)};
        const std::uint64_t last_tick = 1300;
        for (std::uint64_t tick = 0; tick < last_tick; ++tick) {
            strata::sim::run_fixed_steps(*spec.scene, state, 1);
            hashes.push_back(*strata::sim::scene_state_hash(state));
        }
        const block::Summary before = block::summarize(*state.simulation);
        CHECK(before.kills > 0);
        const std::uint64_t back = last_tick - 80;
        REQUIRE(strata::sim::restore_scene_to_tick(state, back));
        CHECK(*strata::sim::scene_state_hash(state) == hashes[back]);
        strata::sim::resimulate_scene_to_tick(*spec.scene, state, last_tick);
        CHECK(*strata::sim::scene_state_hash(state) == hashes[last_tick]);
        REQUIRE(strata::sim::restore_scene_to_tick(state, back));
        const std::vector<block::UnitView> units = block::units_of(*state.simulation);
        const std::vector<Cell> roofs = cells_of_kind(*block::city_of(*state.simulation), CellKind::building);
        REQUIRE_FALSE(units.empty());
        strata::sim::InputFrame change;
        change.tick = back;
        change.edits.push_back(block::command_edit(block::encode_command(block::PlayerCommand{
            block::CommandKind::move_unit, roofs.back().x, roofs.back().y, units[0].x, units[0].y,
            (block::decode_command(block::control_bits(*state.simulation)).serial + 1) %
                block::command_serial_modulus})));
        strata::sim::resimulate_scene_to_tick(*spec.scene, state, last_tick, std::span(&change, 1));
        CHECK(*strata::sim::scene_state_hash(state) != hashes[last_tick]);
        CHECK(block::summarize(*state.simulation).last_result == block::CommandResult::accepted);
    }
}

TEST_CASE("the hash stream of the defence does not depend on the worker count", "[cross_thread]") {
    const std::unique_ptr<strata::jobs::ThreadPool> single = make_pool(1);
    const SceneRunSpec scripted = small_spec(Setup{.seed = 2, .autoplay = true});
    const SceneRunSpec stress = small_spec(Setup{.seed = 3, .stress_walkers = 5000, .autoplay = true});
    const std::vector<std::uint64_t> reference = strata::sim::run_hash_stream(scripted, 1800, single.get());
    const std::vector<std::uint64_t> stress_reference = strata::sim::run_hash_stream(stress, 600, single.get());
    CHECK(reference.front() != reference.back());
    for (const std::uint32_t threads : {2U, 8U, 14U}) {
        INFO("threads " << threads);
        const std::unique_ptr<strata::jobs::ThreadPool> pool = make_pool(threads);
        CHECK(strata::sim::run_hash_stream(scripted, 1800, pool.get()) == reference);
        CHECK(strata::sim::run_hash_stream(stress, 600, pool.get()) == stress_reference);
    }
}

TEST_CASE("the view decides between single walkers and the density layer and never touches the simulation") {
    Player player(Setup{.seed = 5, .stress_walkers = 6000, .autoplay = true});
    player.run(420);
    const std::uint64_t before = *strata::sim::scene_state_hash(player.state());
    const strata::sim::SceneDefinition& scene = block_scene();
    strata::sim::DrawList full;
    strata::sim::collect_scene_draw_list(scene, player.state(), full);
    const block::Summary summary = player.summary();
    REQUIRE(summary.walkers > 5000);
    CHECK(full.static_count > 0);
    CHECK(full.fixed_count >= full.static_count);
    CHECK(full.items.size() >= full.fixed_count + summary.walkers);
    const float side = player.city().width();
    strata::sim::DrawList far;
    strata::sim::collect_scene_draw_list(scene, player.state(), strata::sim::DrawView{0.0F, 0.0F, side, side, 0.8F},
                                         far);
    CHECK(far.static_count == full.static_count);
    CHECK(far.static_revision == full.static_revision);
    CHECK(far.items.size() < full.items.size());
    CHECK(far.items.size() - far.fixed_count == summary.rockets);
    strata::sim::DrawList near;
    const strata::sim::DrawView corner{0.0F, 0.0F, side * 0.25F, side * 0.25F, 6.0F};
    strata::sim::collect_scene_draw_list(scene, player.state(), corner, near);
    const std::size_t shown = near.items.size() - near.fixed_count;
    CHECK(shown > 0);
    CHECK(shown < summary.walkers);
    for (std::size_t index = near.fixed_count; index < near.items.size(); ++index) {
        CHECK(near.items[index].x <= corner.max_x + 4.0F);
        CHECK(near.items[index].y <= corner.max_y + 4.0F);
    }
    strata::sim::DrawList whole;
    strata::sim::collect_scene_draw_list(scene, player.state(), strata::sim::DrawView{0.0F, 0.0F, side, side, 6.0F},
                                         whole);
    CHECK(whole.items.size() == full.items.size());
    CHECK(*strata::sim::scene_state_hash(player.state()) == before);
}

TEST_CASE("flow field rebuild cost", "[.measure]") {
    const FlowCosts costs;
    for (const std::uint32_t map_cells : {192U, 224U, 448U}) {
        const CityMap city = block::generate_city(1, CityParameters{map_cells, 6, 14, 4});
        FlowField field;
        field.load_static_flags(city);
        scatter_obstacles(field, city, 9, 12, 4);
        const auto time_ms = [](auto&& work) {
            constexpr int runs = 50;
            const auto begin = std::chrono::steady_clock::now();
            for (int run = 0; run < runs; ++run) {
                work();
            }
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count() / runs;
        };
        const double integrate = time_ms([&] { field.integrate(costs); });
        const double directions = time_ms([&] { field.derive_directions(0, field.rows(), costs); });
        const std::unique_ptr<strata::jobs::ThreadPool> pool = make_pool(10);
        const double parallel = time_ms(
            [&] { pool->enter([&](strata::jobs::TaskContext task) { field.rebuild_parallel(costs, task); }); });
        std::size_t open_cells = 0;
        for (const std::uint8_t flags : field.flags()) {
            open_cells += (flags & block::cell_solid) == 0 ? 1U : 0U;
        }
        std::printf("map_cells=%u open_cells=%zu integrate_ms=%.3f directions_ms=%.3f rebuild_10_threads_ms=%.3f\n",
                    map_cells, open_cells, integrate, directions, parallel);
    }
}
