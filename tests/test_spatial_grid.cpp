#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "strata/core/pcg32.h"
#include "strata/core/vec2.h"
#include "strata/jobs/parallel_for.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/spatial_grid.h"

namespace {

using strata::core::Pcg32;
using strata::core::Vec2;
using strata::sim::SpatialGrid;
using strata::sim::SpatialGridConfig;

std::vector<std::uint32_t> brute_force(const std::vector<Vec2>& positions, Vec2 center, float radius) {
    std::vector<std::uint32_t> found;
    const float radius_squared = radius * radius;
    for (std::uint32_t item = 0; item < positions.size(); ++item) {
        const float dx = positions[item].x - center.x;
        const float dy = positions[item].y - center.y;
        if (dx * dx + dy * dy <= radius_squared) {
            found.push_back(item);
        }
    }
    return found;
}

std::vector<std::uint32_t> from_grid(const SpatialGrid& grid, Vec2 center, float radius) {
    std::vector<std::uint32_t> found;
    grid.query_radius(center, radius, found);
    std::sort(found.begin(), found.end());
    return found;
}

SpatialGridConfig make_config(float cell_size, std::uint32_t columns, std::uint32_t rows, Vec2 origin = {}) {
    SpatialGridConfig config;
    config.origin = origin;
    config.cell_size = cell_size;
    config.columns = columns;
    config.rows = rows;
    return config;
}

void expect_matches_brute_force(const SpatialGrid& grid, const std::vector<Vec2>& positions,
                                const std::vector<Vec2>& centers, const std::vector<float>& radii) {
    for (const Vec2 center : centers) {
        for (const float radius : radii) {
            CHECK(from_grid(grid, center, radius) == brute_force(positions, center, radius));
        }
    }
}

std::vector<Vec2> random_positions(Pcg32& random, std::size_t count, float low, float high) {
    std::vector<Vec2> positions;
    for (std::size_t index = 0; index < count; ++index) {
        const float x = random.next_float_range(low, high);
        const float y = random.next_float_range(low, high);
        positions.push_back(Vec2{x, y});
    }
    return positions;
}

}

TEST_CASE("radius queries match brute force on random inputs") {
    Pcg32 random(11, 1);
    const std::vector<Vec2> positions = random_positions(random, 1500, 0.0F, 200.0F);
    SpatialGrid grid(make_config(10.0F, 21, 21));
    grid.build(positions);
    const std::vector<Vec2> centers = random_positions(random, 60, -20.0F, 220.0F);
    expect_matches_brute_force(grid, positions, centers, {0.0F, 1.0F, 5.0F, 10.0F, 10.5F, 37.0F, 500.0F});
}

TEST_CASE("items outside the grid extent are still found") {
    Pcg32 random(12, 1);
    const std::vector<Vec2> positions = random_positions(random, 800, -300.0F, 500.0F);
    SpatialGrid grid(make_config(25.0F, 9, 9));
    grid.build(positions);
    const std::vector<Vec2> centers = random_positions(random, 60, -350.0F, 550.0F);
    expect_matches_brute_force(grid, positions, centers, {3.0F, 25.0F, 60.0F, 400.0F});
}

TEST_CASE("an empty grid and an empty query region return nothing") {
    SpatialGrid grid(make_config(10.0F, 4, 4));
    grid.build(std::vector<Vec2>{});
    CHECK(grid.item_count() == 0);
    CHECK(from_grid(grid, Vec2{5.0F, 5.0F}, 100.0F).empty());
    const std::vector<Vec2> positions = {Vec2{1.0F, 1.0F}};
    grid.build(positions);
    CHECK(from_grid(grid, Vec2{35.0F, 35.0F}, 2.0F).empty());
    CHECK(from_grid(grid, Vec2{1.0F, 1.0F}, 0.0F) == std::vector<std::uint32_t>{0});
}

TEST_CASE("all items in one cell and all items at one point") {
    std::vector<Vec2> clustered;
    Pcg32 random(13, 1);
    for (int index = 0; index < 400; ++index) {
        const float x = random.next_float_range(10.0F, 19.9F);
        const float y = random.next_float_range(10.0F, 19.9F);
        clustered.push_back(Vec2{x, y});
    }
    SpatialGrid grid(make_config(10.0F, 5, 5));
    grid.build(clustered);
    CHECK(grid.cell_items(grid.cell_index_of(Vec2{15.0F, 15.0F})).size() == 400);
    expect_matches_brute_force(grid, clustered, {Vec2{15.0F, 15.0F}, Vec2{10.0F, 10.0F}, Vec2{0.0F, 0.0F}},
                               {0.5F, 3.0F, 8.0F, 30.0F});
    const std::vector<Vec2> coincident(100, Vec2{7.0F, 7.0F});
    grid.build(coincident);
    CHECK(from_grid(grid, Vec2{7.0F, 7.0F}, 0.0F).size() == 100);
    CHECK(from_grid(grid, Vec2{7.0F, 8.0F}, 1.0F).size() == 100);
    CHECK(from_grid(grid, Vec2{7.0F, 8.5F}, 1.0F).empty());
}

TEST_CASE("items and queries exactly on cell borders") {
    std::vector<Vec2> positions;
    for (int row = 0; row <= 6; ++row) {
        for (int column = 0; column <= 6; ++column) {
            positions.push_back(Vec2{static_cast<float>(column) * 10.0F, static_cast<float>(row) * 10.0F});
        }
    }
    positions.push_back(Vec2{std::nextafter(10.0F, 0.0F), 10.0F});
    positions.push_back(Vec2{std::nextafter(10.0F, 20.0F), 10.0F});
    SpatialGrid grid(make_config(10.0F, 7, 7));
    grid.build(positions);
    std::vector<Vec2> centers;
    for (int row = 0; row <= 6; ++row) {
        for (int column = 0; column <= 6; ++column) {
            centers.push_back(Vec2{static_cast<float>(column) * 10.0F, static_cast<float>(row) * 10.0F});
        }
    }
    centers.push_back(Vec2{5.0F, 5.0F});
    centers.push_back(Vec2{10.0F, 15.0F});
    expect_matches_brute_force(grid, positions, centers, {0.0F, 10.0F, 14.142136F, 20.0F, 25.0F});
}

TEST_CASE("non finite positions never match and never crash") {
    std::vector<Vec2> positions = {Vec2{1.0F, 1.0F}, Vec2{std::numeric_limits<float>::quiet_NaN(), 2.0F},
                                   Vec2{3.0F, std::numeric_limits<float>::infinity()}, Vec2{4.0F, 4.0F}};
    SpatialGrid grid(make_config(10.0F, 3, 3));
    grid.build(positions);
    CHECK(from_grid(grid, Vec2{2.0F, 2.0F}, 5.0F) == brute_force(positions, Vec2{2.0F, 2.0F}, 5.0F));
}

TEST_CASE("within a cell items keep ascending input order and cells are laid out cell major") {
    Pcg32 random(14, 1);
    const std::vector<Vec2> positions = random_positions(random, 2000, 0.0F, 100.0F);
    SpatialGrid grid(make_config(10.0F, 11, 11));
    grid.build(positions);
    std::size_t total = 0;
    for (std::uint32_t cell = 0; cell < grid.cell_count(); ++cell) {
        const auto items = grid.cell_items(cell);
        total += items.size();
        CHECK(std::is_sorted(items.begin(), items.end()));
        for (const std::uint32_t item : items) {
            CHECK(grid.cell_of(item) == cell);
        }
    }
    CHECK(total == positions.size());
    std::vector<std::uint32_t> expected;
    for (std::uint32_t cell = 0; cell < grid.cell_count(); ++cell) {
        for (std::uint32_t item = 0; item < positions.size(); ++item) {
            if (grid.cell_of(item) == cell) {
                expected.push_back(item);
            }
        }
    }
    const auto sorted = grid.sorted_items();
    CHECK(std::vector<std::uint32_t>(sorted.begin(), sorted.end()) == expected);
}

TEST_CASE("the build result does not depend on how many ranges the phases are split into") {
    Pcg32 random(15, 1);
    const std::vector<Vec2> positions = random_positions(random, 3001, -10.0F, 130.0F);
    SpatialGrid reference(make_config(8.0F, 15, 15));
    reference.build(positions, 1);
    for (const std::uint32_t ranges : {2U, 3U, 7U, 64U, 5000U}) {
        SpatialGrid split(make_config(8.0F, 15, 15));
        split.build(positions, ranges);
        const auto left = reference.sorted_items();
        const auto right = split.sorted_items();
        CHECK(std::vector<std::uint32_t>(left.begin(), left.end()) == std::vector<std::uint32_t>(right.begin(), right.end()));
        for (std::uint32_t cell = 0; cell < reference.cell_count(); ++cell) {
            CHECK(reference.cell_items(cell).size() == split.cell_items(cell).size());
        }
        const Vec2 center{50.0F, 60.0F};
        std::vector<std::uint32_t> first;
        std::vector<std::uint32_t> second;
        reference.query_radius(center, 30.0F, first);
        split.query_radius(center, 30.0F, second);
        CHECK(first == second);
    }
}

TEST_CASE("ranges can be driven phase by phase in any order within a phase") {
    Pcg32 random(16, 1);
    const std::vector<Vec2> positions = random_positions(random, 999, 0.0F, 90.0F);
    SpatialGrid reference(make_config(9.0F, 10, 10));
    reference.build(positions, 1);
    SpatialGrid manual(make_config(9.0F, 10, 10));
    manual.prepare(positions, 4);
    for (const std::uint32_t range : {3U, 0U, 2U, 1U}) {
        manual.count(range);
    }
    manual.prefix_sum();
    for (const std::uint32_t range : {1U, 3U, 0U, 2U}) {
        manual.scatter(range);
    }
    const auto left = reference.sorted_items();
    const auto right = manual.sorted_items();
    CHECK(std::vector<std::uint32_t>(left.begin(), left.end()) == std::vector<std::uint32_t>(right.begin(), right.end()));
}

namespace {

void check_same_layout(const SpatialGrid& left, const SpatialGrid& right) {
    const auto left_items = left.sorted_items();
    const auto right_items = right.sorted_items();
    CHECK(std::vector<std::uint32_t>(left_items.begin(), left_items.end()) ==
          std::vector<std::uint32_t>(right_items.begin(), right_items.end()));
    REQUIRE(left.cell_count() == right.cell_count());
    bool cells_match = true;
    for (std::uint32_t cell = 0; cell < left.cell_count(); ++cell) {
        const auto first = left.cell_items(cell);
        const auto second = right.cell_items(cell);
        cells_match = cells_match && first.data() - left_items.data() == second.data() - right_items.data() &&
                      first.size() == second.size();
    }
    CHECK(cells_match);
    bool slots_match = true;
    for (std::uint32_t item = 0; item < left.item_count(); ++item) {
        slots_match = slots_match && left.cell_of(item) == right.cell_of(item);
    }
    CHECK(slots_match);
}

strata::jobs::ThreadPool grid_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return strata::jobs::ThreadPool(options);
}

}

TEST_CASE("the parallel build equals the sequential stable counting sort bit for bit for every thread count") {
    Pcg32 random(21, 4);
    const std::vector<Vec2> positions = random_positions(random, 70000, -20.0F, 1020.0F);
    const SpatialGridConfig config = make_config(10.0F, 100, 100);
    SpatialGrid reference(config);
    reference.build(positions, 1);
    const std::uint32_t ranges = strata::sim::grid_range_count_for(positions.size());
    CHECK(ranges == 9);
    CHECK(strata::sim::grid_range_count_for(0) == 1);
    CHECK(strata::sim::grid_range_count_for(100000000) == strata::sim::grid_max_range_count);
    for (const std::uint32_t threads : {1U, 2U, 4U, 8U, 14U}) {
        INFO("threads " << threads);
        strata::jobs::ThreadPool pool = grid_pool(threads);
        SpatialGrid parallel(config);
        pool.enter([&](strata::jobs::TaskContext task) { parallel.build_parallel(positions, ranges, task); });
        check_same_layout(reference, parallel);
        expect_matches_brute_force(parallel, positions, {{0.0F, 0.0F}, {500.0F, 500.0F}, {1015.0F, 3.0F}, {-30.0F, 999.0F}},
                                   {0.0F, 7.5F, 10.0F, 33.0F});
        const std::vector<Vec2> fewer(positions.begin(), positions.begin() + 1234);
        SpatialGrid fewer_reference(config);
        fewer_reference.build(fewer, 1);
        pool.enter([&](strata::jobs::TaskContext task) {
            parallel.build_parallel(fewer, strata::sim::grid_range_count_for(fewer.size()), task);
        });
        check_same_layout(fewer_reference, parallel);
    }
}

TEST_CASE("neighbour queries issued from parallel leaves match brute force") {
    Pcg32 random(22, 5);
    const std::vector<Vec2> positions = random_positions(random, 30000, 0.0F, 600.0F);
    const std::vector<Vec2> centers = random_positions(random, 2000, -10.0F, 610.0F);
    const SpatialGridConfig config = make_config(20.0F, 31, 31);
    for (const std::uint32_t threads : {1U, 2U, 8U, 14U}) {
        INFO("threads " << threads);
        strata::jobs::ThreadPool pool = grid_pool(threads);
        SpatialGrid grid(config);
        std::vector<std::vector<std::uint32_t>> found(centers.size());
        pool.enter([&](strata::jobs::TaskContext task) {
            grid.build_parallel(positions, strata::sim::grid_range_count_for(positions.size()), task);
            strata::jobs::parallel_for(task, strata::jobs::IndexRange{0, centers.size()}, 16,
                                       [&](strata::jobs::IndexRange leaf, std::uint32_t) {
                                           for (std::size_t index = leaf.begin; index < leaf.end; ++index) {
                                               grid.query_radius(centers[index], 20.0F, found[index]);
                                               std::sort(found[index].begin(), found[index].end());
                                           }
                                       });
        });
        bool all_match = true;
        for (std::size_t index = 0; index < centers.size(); ++index) {
            all_match = all_match && found[index] == brute_force(positions, centers[index], 20.0F);
        }
        CHECK(all_match);
    }
}
