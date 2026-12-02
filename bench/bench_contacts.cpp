#include <cstddef>
#include <cstdint>
#include <vector>

#include <benchmark/benchmark.h>

#include "strata/core/merge_order.h"
#include "strata/core/vec2.h"
#include "strata/sim/physics_components.h"
#include "strata/sim/physics_frame.h"
#include "strata/sim/physics_kernels.h"
#include "strata/sim/physics_layouts.h"
#include "strata/sim/workload_components.h"

namespace {

namespace physics = strata::sim::physics;
namespace workloads = strata::sim::workloads;

constexpr std::uint64_t pile_seed = 1;
constexpr std::uint32_t pile_body_count = 20000;
constexpr std::uint32_t settle_ticks = 600;
constexpr int measured_iterations = 100;
constexpr int repetitions = 3;

struct SettledPile {
    physics::Settings settings;
    std::vector<physics::SolverBody> bodies;
    std::vector<physics::ContactCache> caches;
    std::size_t contact_count = 0;
    std::size_t dynamic_count = 0;
    double mean_dynamic_speed = 0.0;
};

void load_frame(physics::PhysicsFrame& frame, const SettledPile& pile) {
    frame.resize(pile.bodies.size());
    for (std::uint32_t slot = 0; slot < pile.bodies.size(); ++slot) {
        physics::SolverBody body = pile.bodies[slot];
        if (physics::is_dynamic(body)) {
            body.velocity.x += pile.settings.gravity_x * workloads::tick_seconds;
            body.velocity.y += pile.settings.gravity_y * workloads::tick_seconds;
            frame.set_body(slot, body, pile.caches[slot]);
        } else {
            frame.set_static_body(slot, body);
        }
    }
    frame.finish_bodies();
}

void find_in_cell_order(physics::PhysicsFrame& frame, const SettledPile& pile) {
    load_frame(frame, pile);
    frame.build_grid();
    frame.find_contacts(strata::core::ContactOrder::cell);
}

void find_unsorted_pairs(physics::PhysicsFrame& frame, const SettledPile& pile) {
    load_frame(frame, pile);
    frame.build_grid();
    frame.find_contacts(strata::core::ContactOrder::pair);
}

void find_in_canonical_order(physics::PhysicsFrame& frame, const SettledPile& pile) {
    find_unsorted_pairs(frame, pile);
    frame.order_contacts(strata::core::MergeOrder::canonical, strata::core::ContactOrder::pair);
}

SettledPile initial_pile() {
    const physics::PhysicsLayout layout = physics::make_pile_layout(pile_seed, pile_body_count);
    SettledPile pile;
    pile.settings = layout.settings;
    physics::Settings no_gravity = layout.settings;
    no_gravity.gravity_x = 0.0F;
    no_gravity.gravity_y = 0.0F;
    for (const bool statics : {false, true}) {
        for (const physics::BodySpec& spec : layout.bodies) {
            if (spec.is_static != statics) {
                continue;
            }
            pile.bodies.push_back(statics ? physics::make_static_solver_body(spec.position, spec.body, spec.id)
                                          : physics::make_solver_body(spec.position, spec.velocity, spec.body, spec.id,
                                                                      no_gravity));
        }
    }
    pile.caches.assign(pile.bodies.size(), physics::ContactCache{});
    return pile;
}

SettledPile settle_pile() {
    SettledPile pile = initial_pile();
    physics::PhysicsFrame frame(pile.settings);
    for (std::uint32_t tick = 0; tick < settle_ticks; ++tick) {
        find_in_canonical_order(frame, pile);
        pile.contact_count = frame.contacts().size();
        frame.solve(pile.settings);
        for (std::uint32_t slot = 0; slot < pile.bodies.size(); ++slot) {
            pile.bodies[slot] = frame.body(slot);
            pile.caches[slot] = frame.solved_cache(slot);
        }
    }
    double speed_sum = 0.0;
    for (const physics::SolverBody& body : pile.bodies) {
        if (physics::is_dynamic(body)) {
            ++pile.dynamic_count;
            speed_sum += static_cast<double>(strata::core::length(body.velocity));
        }
    }
    pile.mean_dynamic_speed = pile.dynamic_count == 0 ? 0.0 : speed_sum / static_cast<double>(pile.dynamic_count);
    return pile;
}

const SettledPile& settled_pile() {
    static const SettledPile pile = settle_pile();
    return pile;
}

void report_pile(benchmark::State& state, const SettledPile& pile) {
    state.counters["bodies"] = static_cast<double>(pile.bodies.size());
    state.counters["contacts"] = static_cast<double>(pile.contact_count);
    state.counters["mean_speed"] = pile.mean_dynamic_speed;
}

void produce_canonical_contact_order(benchmark::State& state) {
    const SettledPile& pile = settled_pile();
    physics::PhysicsFrame frame(pile.settings);
    for (auto _ : state) {
        state.PauseTiming();
        find_unsorted_pairs(frame, pile);
        state.ResumeTiming();
        frame.order_contacts(strata::core::MergeOrder::canonical, strata::core::ContactOrder::pair);
        benchmark::ClobberMemory();
    }
    report_pile(state, pile);
}

void solve_in_cell_order(benchmark::State& state) {
    const SettledPile& pile = settled_pile();
    physics::PhysicsFrame frame(pile.settings);
    for (auto _ : state) {
        state.PauseTiming();
        find_in_cell_order(frame, pile);
        state.ResumeTiming();
        frame.solve(pile.settings);
        benchmark::ClobberMemory();
    }
    report_pile(state, pile);
}

void solve_in_canonical_order(benchmark::State& state) {
    const SettledPile& pile = settled_pile();
    physics::PhysicsFrame frame(pile.settings);
    for (auto _ : state) {
        state.PauseTiming();
        find_in_canonical_order(frame, pile);
        state.ResumeTiming();
        frame.solve(pile.settings);
        benchmark::ClobberMemory();
    }
    report_pile(state, pile);
}

}

BENCHMARK(produce_canonical_contact_order)
    ->Unit(benchmark::kMillisecond)
    ->Iterations(measured_iterations)
    ->Repetitions(repetitions);
BENCHMARK(solve_in_cell_order)->Unit(benchmark::kMillisecond)->Iterations(measured_iterations)->Repetitions(repetitions);
BENCHMARK(solve_in_canonical_order)
    ->Unit(benchmark::kMillisecond)
    ->Iterations(measured_iterations)
    ->Repetitions(repetitions);
