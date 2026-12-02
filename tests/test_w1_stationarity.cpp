#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

#include "strata/baseline/workload_factory.h"
#include "strata/core/vec2.h"
#include "strata/sim/flock_kernels.h"
#include "strata/sim/spatial_grid.h"
#include "strata/sim/workload.h"

namespace {

using strata::core::Vec2;
using strata::sim::Architecture;
using strata::sim::LogicalPosition;
using strata::sim::SpatialGrid;
using strata::sim::Workload;
using strata::sim::WorkloadConfig;
using strata::sim::WorkloadId;
namespace flock = strata::sim::workloads::flock;

constexpr std::uint32_t entity_count = 2000;
constexpr int sample_interval = 50;
constexpr int early_first = 300;
constexpr int early_last = 900;
constexpr int late_first = 3000;
constexpr int late_last = 3600;
constexpr double allowed_factor = 1.25;

double mean_neighbour_count(const Workload& workload, const flock::Settings& settings) {
    std::vector<LogicalPosition> exported;
    workload.export_positions(exported);
    std::vector<Vec2> positions;
    positions.reserve(exported.size());
    for (const LogicalPosition& entry : exported) {
        positions.push_back(Vec2{entry.x, entry.y});
    }
    SpatialGrid grid(strata::sim::fit_grid_config(Vec2{0.0F, 0.0F}, Vec2{settings.width, settings.height},
                                                  settings.radius));
    grid.build(positions);
    std::uint64_t total = 0;
    for (const Vec2 position : positions) {
        grid.visit_radius(position, settings.radius, [&](std::uint32_t, Vec2) { ++total; });
    }
    const std::uint64_t pairs = total - positions.size();
    return static_cast<double>(pairs) / static_cast<double>(positions.size());
}

struct Window {
    double sum = 0.0;
    int samples = 0;

    void add(double value) {
        sum += value;
        ++samples;
    }

    double mean() const { return samples == 0 ? 0.0 : sum / samples; }
};

}

TEST_CASE("W1 mean neighbour count is stationary over 3600 ticks", "[quick]") {
    WorkloadConfig config;
    config.seed = 1;
    config.entity_count = entity_count;
    auto workload = strata::baseline::create_workload(Architecture::strata, WorkloadId::w1_flocking, config);
    REQUIRE(workload != nullptr);
    const flock::Settings settings = flock::make_benchmark_settings(entity_count);
    Window early;
    Window late;
    std::vector<double> series;
    for (int tick = 1; tick <= late_last; ++tick) {
        workload->step();
        if (tick % sample_interval != 0) {
            continue;
        }
        const double value = mean_neighbour_count(*workload, settings);
        series.push_back(value);
        if (tick >= early_first && tick <= early_last) {
            early.add(value);
        }
        if (tick >= late_first && tick <= late_last) {
            late.add(value);
        }
    }
    std::fprintf(stderr, "W1 mean neighbours at %u entities, every %d ticks:", entity_count, sample_interval);
    for (const double value : series) {
        std::fprintf(stderr, " %.2f", value);
    }
    std::fprintf(stderr, "\nearly %.3f late %.3f ratio %.3f\n", early.mean(), late.mean(), late.mean() / early.mean());
    REQUIRE(early.samples > 0);
    REQUIRE(late.samples > 0);
    CHECK(late.mean() <= early.mean() * allowed_factor);
    CHECK(late.mean() >= early.mean() / allowed_factor);
}
