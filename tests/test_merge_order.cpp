#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

#include "strata/core/merge_order.h"
#include "strata/core/pcg32.h"
#include "strata/ecs/query.h"
#include "strata/ecs/read_view.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/system_params.h"
#include "strata/ecs/world.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"
#include "strata/sim/flocking_systems.h"
#include "strata/sim/workload_components.h"

namespace {

using strata::core::MergeOrder;
using strata::ecs::ChunkOutputs;
using strata::ecs::ChunkPartials;
using strata::ecs::Query;
using strata::ecs::Read;
using strata::ecs::Scheduler;
using strata::ecs::SystemContext;
using strata::ecs::World;
using strata::sim::workloads::LogicalId;
using strata::sim::workloads::Position;
using strata::sim::workloads::Velocity;

constexpr std::uint32_t tested_thread_counts[] = {1, 2, 8, 14};

strata::jobs::ThreadPool make_pool(std::uint32_t threads) {
    strata::jobs::PoolOptions options;
    options.thread_count = threads;
    options.record_timing = false;
    return strata::jobs::ThreadPool(options);
}

struct Reduction {
    float sum = 0.0F;
    std::uint64_t count = 0;
    std::vector<std::uint32_t> collected;
};

template <MergeOrder order>
Reduction reduce_in(std::uint32_t threads) {
    World world(11);
    world.register_component<Position>();
    world.register_component<LogicalId>();
    strata::core::Pcg32 random(5, 3);
    for (std::uint32_t id = 0; id < 30000; ++id) {
        world.create_with(Position{random.next_float_range(-500.0F, 500.0F), 0.0F}, LogicalId{id});
    }
    Reduction result;
    Scheduler scheduler;
    scheduler.add_system<Query<Read<Position>, Read<LogicalId>>>(
        world, "reduce",
        [&result, partials = ChunkPartials<float>{}, counts = ChunkPartials<std::uint64_t>{},
         outputs = ChunkOutputs<std::uint32_t>{}](SystemContext& context, auto& query) mutable {
            result.sum = query.template reduce_chunks_in<order>(
                context, partials, 0.0F,
                [](const auto& view) {
                    float chunk_sum = 0.0F;
                    for (const Position& position : view.template read<Position>()) {
                        chunk_sum += position.x;
                    }
                    return chunk_sum;
                },
                std::plus<>{});
            result.count = query.template reduce_chunks_in<order>(
                context, counts, std::uint64_t{0},
                [](const auto& view) { return static_cast<std::uint64_t>(view.size()); }, std::plus<>{});
            query.template collect_chunks_in<order>(
                context, outputs, result.collected, [](const auto& view, std::vector<std::uint32_t>& out) {
                    for (const LogicalId& id : view.template read<LogicalId>()) {
                        if (id.value % 31 == 0) {
                            out.push_back(id.value);
                        }
                    }
                });
        });
    strata::jobs::ThreadPool pool = make_pool(threads);
    scheduler.run(world, pool);
    return result;
}

std::vector<std::uint32_t> sorted(std::vector<std::uint32_t> values) {
    std::sort(values.begin(), values.end());
    return values;
}

struct FlockRun {
    std::vector<std::uint32_t> ids;
    std::vector<Position> positions;
};

FlockRun run_flock(MergeOrder order, std::uint32_t threads, int ticks) {
    namespace flock = strata::sim::workloads::flock;
    const flock::Settings settings = flock::make_settings(6000);
    World world(21);
    strata::sim::register_flocking_types(world, settings);
    strata::sim::create_flock(world, 21, 6000, settings);
    strata::sim::FlockingFrame frame(settings);
    Scheduler scheduler;
    strata::sim::add_flocking_systems(world, scheduler, frame, order);
    strata::jobs::ThreadPool pool = make_pool(threads);
    for (int tick = 0; tick < ticks; ++tick) {
        scheduler.run(world, pool);
    }
    FlockRun run;
    for (std::size_t index = 0; index < world.archetype_count(); ++index) {
        const strata::ecs::Archetype& archetype = world.archetype(index);
        for (std::uint32_t chunk = 0; chunk < archetype.chunk_count(); ++chunk) {
            const auto positions = strata::ecs::read_column<Position>(world, archetype, chunk);
            const auto ids = strata::ecs::read_column<LogicalId>(world, archetype, chunk);
            for (std::size_t row = 0; row < positions.size(); ++row) {
                run.ids.push_back(ids[row].value);
                run.positions.push_back(positions[row]);
            }
        }
    }
    return run;
}

}

TEST_CASE("the canonical sort switch point sorts only in canonical order") {
    std::vector<int> values = {3, 1, 2};
    strata::core::sort_into_canonical_order<MergeOrder::completion>(values, std::less<>{});
    CHECK(values == std::vector<int>{3, 1, 2});
    strata::core::sort_into_canonical_order<MergeOrder::canonical>(values, std::less<>{});
    CHECK(values == std::vector<int>{1, 2, 3});
    CHECK(std::string_view(strata::core::merge_order_name(MergeOrder::canonical)) == "ordered");
    CHECK(std::string_view(strata::core::merge_order_name(MergeOrder::completion)) == "unordered");
}

TEST_CASE("the radix sort equals a stable comparison sort on the key") {
    using strata::core::KeyedIndex;
    for (const std::uint32_t key_bits : {1U, 11U, 12U, 30U, 64U}) {
        INFO("key bits " << key_bits);
        strata::core::Pcg32 random(key_bits, 3);
        std::vector<KeyedIndex> items;
        for (std::uint32_t index = 0; index < 5000; ++index) {
            const std::uint64_t high = random.next_u32();
            const std::uint64_t low = random.next_u32();
            const std::uint64_t wide = (high << 32U) | low;
            const std::uint64_t key = key_bits == 64 ? wide : wide & ((std::uint64_t{1} << key_bits) - 1);
            items.push_back(KeyedIndex{key, index, 0});
        }
        std::vector<KeyedIndex> expected = items;
        std::stable_sort(expected.begin(), expected.end(),
                         [](const KeyedIndex& left, const KeyedIndex& right) { return left.key < right.key; });
        std::vector<KeyedIndex> scratch;
        strata::core::radix_sort_into_canonical_order<MergeOrder::canonical>(items, scratch);
        REQUIRE(items.size() == expected.size());
        for (std::size_t position = 0; position < items.size(); ++position) {
            REQUIRE(items[position].key == expected[position].key);
            REQUIRE(items[position].index == expected[position].index);
        }
        std::vector<KeyedIndex> untouched = expected;
        std::reverse(untouched.begin(), untouched.end());
        const std::vector<KeyedIndex> reversed = untouched;
        strata::core::radix_sort_into_canonical_order<MergeOrder::completion>(untouched, scratch);
        CHECK(untouched.front().index == reversed.front().index);
    }
    std::vector<KeyedIndex> empty;
    std::vector<KeyedIndex> scratch;
    strata::core::radix_sort_into_canonical_order<MergeOrder::canonical>(empty, scratch);
    CHECK(empty.empty());
    CHECK(strata::core::radix_pass_count(0) == 0);
    CHECK(strata::core::radix_pass_count(2047) == 1);
    CHECK(strata::core::radix_pass_count(2048) == 2);
}

TEST_CASE("canonical reductions and collections are bit identical at every thread count") {
    const Reduction reference = reduce_in<MergeOrder::canonical>(1);
    CHECK(reference.count == 30000);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        const Reduction result = reduce_in<MergeOrder::canonical>(threads);
        CHECK(std::bit_cast<std::uint32_t>(result.sum) == std::bit_cast<std::uint32_t>(reference.sum));
        CHECK(result.collected == reference.collected);
        CHECK(result.count == reference.count);
    }
}

TEST_CASE("completion order reductions lose no partial result and keep every collected item") {
    const Reduction reference = reduce_in<MergeOrder::canonical>(1);
    const Reduction single = reduce_in<MergeOrder::completion>(1);
    CHECK(single.collected == reference.collected);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        const Reduction result = reduce_in<MergeOrder::completion>(threads);
        CHECK(result.count == 30000);
        CHECK(sorted(result.collected) == reference.collected);
        const float tolerance = 4.0F;
        const float difference = result.sum - reference.sum;
        CHECK((difference < 0.0F ? -difference : difference) <= tolerance);
    }
}

TEST_CASE("the completion order flock snapshot covers every boid once and matches canonical order on one thread") {
    const FlockRun canonical = run_flock(MergeOrder::canonical, 1, 8);
    const FlockRun completion_single = run_flock(MergeOrder::completion, 1, 8);
    REQUIRE(completion_single.positions.size() == canonical.positions.size());
    for (std::size_t index = 0; index < canonical.positions.size(); ++index) {
        CHECK(std::bit_cast<std::uint32_t>(completion_single.positions[index].x) ==
              std::bit_cast<std::uint32_t>(canonical.positions[index].x));
    }
    for (const std::uint32_t threads : {2U, 8U, 14U}) {
        INFO("threads " << threads);
        const FlockRun completion = run_flock(MergeOrder::completion, threads, 8);
        REQUIRE(completion.ids == canonical.ids);
        float largest = 0.0F;
        for (std::size_t index = 0; index < canonical.positions.size(); ++index) {
            const float dx = completion.positions[index].x - canonical.positions[index].x;
            const float dy = completion.positions[index].y - canonical.positions[index].y;
            largest = std::max({largest, dx < 0.0F ? -dx : dx, dy < 0.0F ? -dy : dy});
        }
        CHECK(largest < 1e-2F);
    }
}
