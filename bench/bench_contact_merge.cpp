#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/physics_components.h"
#include "strata/sim/physics_frame.h"
#include "strata/sim/physics_kernels.h"
#include "strata/sim/physics_layouts.h"
#include "strata/sim/workload_components.h"

namespace {

namespace physics = strata::sim::physics;
namespace workloads = strata::sim::workloads;
using strata::core::ContactOrder;
using strata::core::MergeOrder;

constexpr std::uint64_t pile_seed = 1;

struct Pile {
    physics::Settings settings;
    std::vector<physics::SolverBody> bodies;
    std::vector<physics::ContactCache> caches;
};

struct Timing {
    double find_ms = 0.0;
    double solve_ms = 0.0;
    std::size_t contacts = 0;
};

double elapsed_ms(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : (values[middle - 1] + values[middle]) / 2.0;
}

Pile initial_pile(std::uint32_t body_count) {
    const physics::PhysicsLayout layout = physics::make_pile_layout(pile_seed, body_count);
    Pile pile;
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

void load_frame(physics::PhysicsFrame& frame, const Pile& pile) {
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

Timing step_frame(physics::PhysicsFrame& frame, const Pile& pile, strata::jobs::ThreadPool& pool, MergeOrder order) {
    Timing timing;
    load_frame(frame, pile);
    pool.enter([&](strata::jobs::TaskContext task) {
        frame.build_grid_parallel(task);
        const auto find_start = std::chrono::steady_clock::now();
        frame.find_contacts_parallel(task, order, ContactOrder::cell);
        frame.order_contacts(order, ContactOrder::cell);
        timing.find_ms = elapsed_ms(find_start);
    });
    timing.contacts = frame.contacts().size();
    const auto solve_start = std::chrono::steady_clock::now();
    frame.solve(pile.settings);
    timing.solve_ms = elapsed_ms(solve_start);
    return timing;
}

void settle(Pile& pile, std::uint32_t ticks, strata::jobs::ThreadPool& pool, MergeOrder order) {
    physics::PhysicsFrame frame(pile.settings);
    for (std::uint32_t tick = 0; tick < ticks; ++tick) {
        step_frame(frame, pile, pool, order);
        for (std::uint32_t slot = 0; slot < pile.bodies.size(); ++slot) {
            pile.bodies[slot] = frame.body(slot);
            pile.caches[slot] = frame.solved_cache(slot);
        }
    }
}

void measure(const Pile& pile, std::uint32_t threads, MergeOrder order, std::uint32_t iterations) {
    strata::jobs::ThreadPool pool(threads);
    physics::PhysicsFrame frame(pile.settings);
    std::vector<double> find_ms;
    std::vector<double> solve_ms;
    std::size_t contacts = 0;
    step_frame(frame, pile, pool, order);
    for (std::uint32_t iteration = 0; iteration < iterations; ++iteration) {
        const Timing timing = step_frame(frame, pile, pool, order);
        find_ms.push_back(timing.find_ms);
        solve_ms.push_back(timing.solve_ms);
        contacts = timing.contacts;
    }
    std::printf("threads=%u merge=%s contacts=%zu find_median_ms=%.3f solve_median_ms=%.3f solve_min_ms=%.3f "
                "solve_max_ms=%.3f iterations=%u\n",
                threads, strata::core::merge_order_name(order), contacts, median(find_ms), median(solve_ms),
                *std::min_element(solve_ms.begin(), solve_ms.end()), *std::max_element(solve_ms.begin(), solve_ms.end()),
                iterations);
    std::fflush(stdout);
}

std::uint32_t argument_or(int argc, char** argv, int index, std::uint32_t fallback) {
    return argc > index ? static_cast<std::uint32_t>(std::strtoul(argv[index], nullptr, 10)) : fallback;
}

}

int main(int argc, char** argv) {
    const std::uint32_t body_count = argument_or(argc, argv, 1, 1000000);
    const std::uint32_t settle_ticks = argument_or(argc, argv, 2, 800);
    const std::uint32_t iterations = argument_or(argc, argv, 3, 30);
    const std::uint32_t wide_threads = argument_or(argc, argv, 4, 10);
    const MergeOrder settle_order = argument_or(argc, argv, 5, 0) == 0 ? MergeOrder::canonical : MergeOrder::completion;
    Pile pile = initial_pile(body_count);
    {
        strata::jobs::ThreadPool settle_pool(wide_threads);
        settle(pile, settle_ticks, settle_pool, settle_order);
    }
    std::printf("bodies=%zu settle_ticks=%u settle_merge=%s settle_threads=%u\n", pile.bodies.size(), settle_ticks,
                strata::core::merge_order_name(settle_order), wide_threads);
    for (const std::uint32_t threads : {1U, wide_threads}) {
        for (const MergeOrder order : {MergeOrder::canonical, MergeOrder::completion, MergeOrder::canonical}) {
            measure(pile, threads, order, iterations);
        }
    }
    return 0;
}
