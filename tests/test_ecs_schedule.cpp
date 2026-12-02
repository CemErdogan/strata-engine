#include <catch2/catch_test_macros.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <csignal>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <vector>

#include "ecs_test_components.h"
#include "strata/core/assertion.h"
#include "strata/core/pcg32.h"
#include "strata/ecs/chunk_results.h"
#include "strata/ecs/query.h"
#include "strata/ecs/schedule_layout.h"
#include "strata/ecs/scheduler.h"
#include "strata/ecs/system_params.h"
#include "strata/ecs/tick_timing.h"
#include "strata/ecs/world.h"
#include "strata/jobs/pool_options.h"
#include "strata/jobs/thread_pool.h"

using namespace strata::ecs;
using strata::core::Pcg32;
using strata::jobs::PoolOptions;
using strata::jobs::ThreadPool;
using strata_test::Counter;
using strata_test::Frozen;
using strata_test::Gravity;
using strata_test::Health;
using strata_test::Position;
using strata_test::Velocity;

namespace {

constexpr std::uint32_t tested_thread_counts[] = {1, 2, 4, 8, 14};

ThreadPool make_pool(std::uint32_t threads, bool timing = false) {
    PoolOptions options;
    options.thread_count = threads;
    options.record_timing = timing;
    return ThreadPool(options);
}

SystemAccess access(std::initializer_list<std::uint32_t> reads, std::initializer_list<std::uint32_t> writes,
                    std::initializer_list<std::uint32_t> resource_reads = {},
                    std::initializer_list<std::uint32_t> resource_writes = {}) {
    SystemAccess result;
    for (const std::uint32_t id : reads) {
        result.component_reads.set(id);
    }
    for (const std::uint32_t id : writes) {
        result.component_writes.set(id);
    }
    for (const std::uint32_t id : resource_reads) {
        result.resource_reads.set(id);
    }
    for (const std::uint32_t id : resource_writes) {
        result.resource_writes.set(id);
    }
    return result;
}

SystemAccess random_access(Pcg32& random) {
    SystemAccess result;
    for (std::uint32_t id = 0; id < 6; ++id) {
        const std::uint32_t roll = random.bounded(6);
        if (roll == 0) {
            result.component_reads.set(id);
        } else if (roll == 1) {
            result.component_writes.set(id);
        }
    }
    for (std::uint32_t id = 0; id < 3; ++id) {
        const std::uint32_t roll = random.bounded(8);
        if (roll == 0) {
            result.resource_reads.set(id);
        } else if (roll == 1) {
            result.resource_writes.set(id);
        }
    }
    result.records_commands = random.bounded(2) == 0;
    return result;
}

void register_all(World& world) {
    world.register_component<Position>();
    world.register_component<Velocity>();
    world.register_component<Health>();
    world.register_component<Frozen>();
}

}

TEST_CASE("systems with conflicting writes never share a stage and keep registration order") {
    Pcg32 random(7, 3);
    for (int trial = 0; trial < 300; ++trial) {
        std::vector<SystemAccess> accesses;
        const std::uint32_t count = 1 + random.bounded(12);
        for (std::uint32_t index = 0; index < count; ++index) {
            accesses.push_back(random_access(random));
        }
        const ScheduleLayout layout = build_schedule_layout(accesses);
        REQUIRE(layout.stage_of_system.size() == count);
        std::size_t placed = 0;
        for (std::uint32_t stage = 0; stage < layout.stages.size(); ++stage) {
            const std::vector<std::uint32_t>& systems = layout.stages[stage].systems;
            CHECK_FALSE(systems.empty());
            placed += systems.size();
            for (std::size_t first = 0; first < systems.size(); ++first) {
                CHECK(layout.stage_of_system[systems[first]] == stage);
                if (first > 0) {
                    CHECK(systems[first - 1] < systems[first]);
                }
                for (std::size_t second = first + 1; second < systems.size(); ++second) {
                    CHECK_FALSE(accesses[systems[first]].conflicts_with(accesses[systems[second]]));
                }
            }
        }
        CHECK(placed == count);
        for (std::uint32_t later = 0; later < count; ++later) {
            for (std::uint32_t earlier = 0; earlier < later; ++earlier) {
                if (accesses[earlier].conflicts_with(accesses[later])) {
                    CHECK(layout.stage_of_system[earlier] < layout.stage_of_system[later]);
                }
            }
        }
    }
}

TEST_CASE("read read sharing is allowed and write conflicts are recorded with their reason") {
    const std::vector<SystemAccess> accesses = {
        access({0, 1}, {}),
        access({0, 1}, {}),
        access({0}, {1}),
        access({1}, {}),
        access({}, {2}),
    };
    const ScheduleLayout layout = build_schedule_layout(accesses);
    REQUIRE(layout.stages.size() == 3);
    CHECK(layout.stages[0].systems == std::vector<std::uint32_t>{0, 1, 4});
    CHECK(layout.stages[1].systems == std::vector<std::uint32_t>{2});
    CHECK(layout.stages[2].systems == std::vector<std::uint32_t>{3});
    REQUIRE(layout.conflicts.size() == 3);
    CHECK(layout.conflicts[0].earlier == 0);
    CHECK(layout.conflicts[0].later == 2);
    CHECK(layout.conflicts[0].components.test(1));
    CHECK_FALSE(layout.conflicts[0].components.test(0));
    CHECK(layout.conflicts[2].earlier == 2);
    CHECK(layout.conflicts[2].later == 3);
}

TEST_CASE("resource conflicts separate stages and resource reads share one") {
    const std::vector<SystemAccess> accesses = {
        access({}, {0}, {0}, {}),
        access({}, {1}, {0}, {}),
        access({}, {2}, {}, {0}),
        access({}, {3}, {}, {0}),
        access({}, {4}, {1}, {}),
    };
    const ScheduleLayout layout = build_schedule_layout(accesses);
    CHECK(layout.stage_of_system == std::vector<std::uint32_t>{0, 0, 1, 2, 0});
    REQUIRE(layout.conflicts.size() == 5);
    CHECK(layout.conflicts[4].earlier == 2);
    CHECK(layout.conflicts[4].later == 3);
    CHECK(layout.conflicts[0].resources.test(0));
    CHECK(layout.conflicts[0].components.empty());
}

TEST_CASE("command recording alone does not create a conflict") {
    SystemAccess first = access({0}, {});
    first.records_commands = true;
    SystemAccess second = access({0}, {});
    second.records_commands = true;
    const std::vector<SystemAccess> accesses = {first, second};
    CHECK(build_schedule_layout(accesses).stages.size() == 1);
}

TEST_CASE("the stage layout is a pure function of registration order and declarations") {
    const auto build = [](std::uint32_t threads) {
        World world;
        register_all(world);
        world.insert_resource(Gravity{1.0F});
        world.insert_resource(Counter{});
        Scheduler scheduler;
        scheduler.add_system<Query<Write<Velocity>>, Res<Gravity>>(world, "a", [](SystemContext&, auto&, auto&) {});
        scheduler.add_system<Query<Read<Velocity>, Write<Position>>>(world, "b", [](SystemContext&, auto&) {});
        scheduler.add_system<Query<Read<Health>>, ResMut<Counter>>(world, "c", [](SystemContext&, auto&, auto&) {});
        scheduler.add_system<Query<Read<Position>>, Commands>(world, "d", [](SystemContext&, auto&, auto&) {});
        scheduler.add_system<ResMut<Gravity>>(world, "e", [](SystemContext&, auto&) {});
        ThreadPool pool = make_pool(threads);
        const ScheduleLayout before = scheduler.layout();
        for (int tick = 0; tick < 3; ++tick) {
            scheduler.run(world, pool);
        }
        CHECK(scheduler.layout() == before);
        return before;
    };
    const ScheduleLayout reference = build(1);
    CHECK(reference.stage_of_system == std::vector<std::uint32_t>{0, 1, 0, 2, 1});
    for (const std::uint32_t threads : tested_thread_counts) {
        CHECK(build(threads) == reference);
    }
    const std::vector<SystemAccess> declared = {access({}, {1}, {0}, {}), access({1}, {0}), access({2}, {}, {}, {1}),
                                                access({0}, {}), access({}, {}, {}, {0})};
    CHECK(build_schedule_layout(declared).stage_of_system == reference.stage_of_system);
}

namespace {

std::uint64_t churn_hash(std::uint32_t threads, bool parallel) {
    World world(11);
    register_all(world);
    for (int index = 0; index < 6000; ++index) {
        world.create_with(Health{index}, Position{static_cast<float>(index), 0.0F});
    }
    Scheduler scheduler;
    scheduler.add_system<Query<Read<Health>, Read<Position>>, Commands>(
        world, "churn", [parallel](SystemContext& context, auto& query, Commands& commands) {
            const auto body = [&](const auto& view) {
                const auto healths = view.template read<Health>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    Pcg32 random = context.random(view.entity(row));
                    const std::uint32_t roll = random.bounded(10);
                    auto recorder = commands.at(view, row);
                    if (roll == 0) {
                        recorder.destroy(view.entity(row));
                    } else if (roll == 1) {
                        const PendingEntity child = recorder.create(Health{healths[row].value + 100000});
                        recorder.add(child, Position{1.0F, 2.0F});
                    } else if (roll == 2) {
                        recorder.add(view.entity(row), Frozen{});
                    } else if (roll == 3) {
                        recorder.add(view.entity(row), Velocity{static_cast<float>(row), 1.0F});
                        recorder.template remove<Position>(view.entity(row));
                    }
                }
            };
            if (parallel) {
                query.for_each_chunk_parallel(context, body);
            } else {
                query.for_each_chunk(context, body);
            }
            commands.outside_iteration().create(Health{-1});
        });
    scheduler.add_system<Query<Write<Health>, With<Frozen>>, Commands>(
        world, "thaw", [parallel](SystemContext& context, auto& query, Commands& commands) {
            const auto body = [&](const auto& view) {
                const auto healths = view.template write<Health>();
                for (std::uint32_t row = 0; row < view.size(); ++row) {
                    healths[row].value += 1;
                    if (context.random(view.entity(row)).bounded(3) == 0) {
                        commands.at(view, row).template remove<Frozen>(view.entity(row));
                    }
                }
            };
            if (parallel) {
                query.for_each_chunk_parallel(context, body);
            } else {
                query.for_each_chunk(context, body);
            }
        });
    ThreadPool pool = make_pool(threads);
    std::uint64_t combined = 0;
    for (int tick = 0; tick < 12; ++tick) {
        scheduler.run(world, pool);
        combined = combined * 31 + world.state_hash();
    }
    return combined;
}

}

TEST_CASE("command merge order under many workers equals the single thread order") {
    const std::uint64_t sequential = churn_hash(1, false);
    CHECK(churn_hash(1, true) == sequential);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        CHECK(churn_hash(threads, true) == sequential);
        CHECK(churn_hash(threads, false) == sequential);
    }
}

namespace {

std::uint64_t two_loop_hash(std::uint32_t threads) {
    World world(5);
    register_all(world);
    for (int index = 0; index < 5000; ++index) {
        world.create_with(Health{index}, Position{});
    }
    Scheduler scheduler;
    scheduler.add_system<Query<Read<Health>>, Commands>(
        world, "same_chunks_twice", [](SystemContext& context, auto& query, Commands& commands) {
            query.for_each_chunk_parallel(context, [&](const auto& view) {
                for (std::uint32_t row = 0; row < view.size(); row += 7) {
                    commands.at(view, row).create(Health{static_cast<std::int32_t>(row)});
                }
            });
            query.for_each_chunk_parallel(context, [&](const auto& view) {
                for (std::uint32_t row = 0; row < view.size(); row += 5) {
                    const PendingEntity spawned = commands.at(view, row).create(Position{1.0F, 0.0F});
                    commands.at(view, row).add(spawned, Health{-static_cast<std::int32_t>(row)});
                }
            });
        });
    ThreadPool pool = make_pool(threads);
    std::uint64_t combined = 0;
    for (int tick = 0; tick < 4; ++tick) {
        scheduler.run(world, pool);
        combined = combined * 31 + world.state_hash();
    }
    return combined;
}

}

TEST_CASE("keyed commands from two parallel loops of one system are ordered by loop ordinal") {
    World world;
    register_all(world);
    world.create_with(Health{1});
    Query<Read<Health>> query(world);
    const auto chunks = query.chunks(world);
    REQUIRE(chunks.size() == 1);
    const auto first = query.view(world, chunks[0], world.change_version(), ChunkVisit{0, 0, 3});
    const auto second = query.view(world, chunks[0], world.change_version(), ChunkVisit{1, 0, 5});
    CHECK(first.command_key(2, 0) < second.command_key(2, 0));
    CHECK(second.command_key(2, 0) < CommandKey{2});
    CHECK(first.worker_index() == 3);

    const std::uint64_t reference = two_loop_hash(1);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        CHECK(two_loop_hash(threads) == reference);
    }
}

TEST_CASE("chunk partials fold and chunk outputs concatenate in chunk order") {
    ChunkPartials<double> partials;
    partials.reset(4, 0.0);
    partials[2] = 3.0;
    partials[0] = 1.0;
    partials[3] = 4.0;
    partials[1] = 2.0;
    std::vector<double> order;
    partials.fold_in_chunk_order(0.0, [&order](double sum, double value) {
        order.push_back(value);
        return sum + value;
    });
    CHECK(order == std::vector<double>{1.0, 2.0, 3.0, 4.0});

    ChunkPartials<bool> flags;
    flags.reset(3, false);
    flags[1] = true;
    CHECK(flags.fold_in_chunk_order(false, [](bool left, bool right) { return left || right; }));

    ChunkOutputs<int> outputs;
    outputs.reset(3);
    outputs[2] = {7, 8};
    outputs[0] = {1};
    outputs[1] = {};
    std::vector<int> concatenated = {0};
    outputs.append_in_chunk_order(concatenated);
    CHECK(concatenated == std::vector<int>{0, 1, 7, 8});
    outputs.reset(2);
    CHECK(outputs.total_size() == 0);
}

namespace {

struct ReductionResult {
    std::uint32_t sum_bits = 0;
    std::vector<std::int32_t> collected;
    std::uint64_t count = 0;
};

ReductionResult reduce_with(std::uint32_t threads) {
    World world(3);
    register_all(world);
    world.insert_resource(Counter{});
    Pcg32 random(99, 1);
    for (int index = 0; index < 20000; ++index) {
        const float x = random.next_float_range(-1000.0F, 1000.0F);
        if (index % 3 == 0) {
            world.create_with(Position{x, 0.0F}, Health{index}, Frozen{});
        } else {
            world.create_with(Position{x, 0.0F}, Health{index});
        }
    }
    ReductionResult result;
    Scheduler scheduler;
    scheduler.add_system<Query<Read<Position>, Read<Health>>, ResMut<Counter>>(
        world, "reduce",
        [&result, partials = ChunkPartials<float>{}, outputs = ChunkOutputs<std::int32_t>{}](
            SystemContext& context, auto& query, auto& counter) mutable {
            const float sum = query.reduce_chunks(
                context, partials, 0.0F,
                [](const auto& view) {
                    float chunk_sum = 0.0F;
                    for (const Position& position : view.template read<Position>()) {
                        chunk_sum += position.x;
                    }
                    return chunk_sum;
                },
                std::plus<>{});
            result.sum_bits = std::bit_cast<std::uint32_t>(sum);
            counter->value += query.reduce_chunks(
                context, std::uint64_t{0},
                [](const auto& view) { return static_cast<std::uint64_t>(view.size()); }, std::plus<>{});
            result.collected.clear();
            query.collect_chunks(context, outputs, result.collected,
                                 [](const auto& view, std::vector<std::int32_t>& out) {
                                     for (const Health& health : view.template read<Health>()) {
                                         if (health.value % 97 == 0) {
                                             out.push_back(health.value);
                                         }
                                     }
                                 });
        });
    ThreadPool pool = make_pool(threads);
    scheduler.run(world, pool);
    result.count = world.resource<Counter>()->value;
    return result;
}

}

TEST_CASE("parallel reductions and collections over chunks are bit identical across thread counts", "[cross_thread]") {
    const ReductionResult reference = reduce_with(1);
    CHECK(reference.count == 20000);
    CHECK(reference.collected.size() > 100);
    for (const std::uint32_t threads : tested_thread_counts) {
        INFO("threads " << threads);
        const ReductionResult result = reduce_with(threads);
        CHECK(result.sum_bits == reference.sum_bits);
        CHECK(result.collected == reference.collected);
        CHECK(result.count == reference.count);
    }
}

TEST_CASE("change filters see the same writes when stages run in parallel") {
    const auto observe = [](std::uint32_t threads) {
        World world;
        register_all(world);
        for (int index = 0; index < 3000; ++index) {
            world.create_with(Position{}, Velocity{}, Health{index});
        }
        Scheduler scheduler;
        std::vector<std::size_t> seen;
        scheduler.add_system<Query<Read<Position>, Changed<Velocity>>>(
            world, "observer", [&seen](SystemContext& context, auto& query) {
                std::size_t chunks = 0;
                query.for_each_chunk(context, [&chunks](const auto&) { ++chunks; });
                seen.push_back(chunks);
            });
        scheduler.add_system<Query<Write<Health>>>(world, "unrelated", [](SystemContext& context, auto& query) {
            query.for_each_chunk_parallel(context, [](const auto& view) {
                for (Health& health : view.template write<Health>()) {
                    ++health.value;
                }
            });
        });
        scheduler.add_system<Query<Write<Velocity>>>(world, "late_writer", [](SystemContext& context, auto& query) {
            if (context.tick() == 1) {
                query.for_each_chunk_parallel(context,
                                              [](const auto& view) { view.template write<Velocity>()[0].x = 1.0F; });
            }
        });
        ThreadPool pool = make_pool(threads);
        for (int tick = 0; tick < 3; ++tick) {
            scheduler.run(world, pool);
        }
        CHECK(scheduler.layout().stage_of_system == std::vector<std::uint32_t>{0, 0, 1});
        return seen;
    };
    const std::vector<std::size_t> reference = observe(1);
    CHECK(reference[1] == 0);
    CHECK(reference[0] == reference[2]);
    for (const std::uint32_t threads : tested_thread_counts) {
        CHECK(observe(threads) == reference);
    }
}

TEST_CASE("job timing reaches a per tick view only when recording and capture are both on") {
    World world;
    register_all(world);
    for (int index = 0; index < 4000; ++index) {
        world.create_with(Position{}, Velocity{1.0F, 0.0F});
    }
    Scheduler scheduler;
    scheduler.add_system<Query<Write<Velocity>>>(world, "first", [](SystemContext& context, auto& query) {
        query.for_each_chunk_parallel(context, [](const auto& view) {
            for (Velocity& velocity : view.template write<Velocity>()) {
                velocity.y += 1.0F;
            }
        });
    });
    scheduler.add_system<Query<Write<Position>, Read<Velocity>>>(world, "second", [](SystemContext& context, auto& query) {
        query.for_each_chunk_parallel(context, [](const auto& view) {
            const auto velocities = view.template read<Velocity>();
            const auto positions = view.template write<Position>();
            for (std::uint32_t row = 0; row < view.size(); ++row) {
                positions[row].x += velocities[row].x;
            }
        });
    });
    ThreadPool pool = make_pool(4, true);

    scheduler.run(world, pool);
    CHECK_FALSE(scheduler.last_tick_timing().valid);

    scheduler.set_timing_capture(true);
    scheduler.run(world, pool);
    const TickTiming& timing = scheduler.last_tick_timing();
    REQUIRE(timing.valid);
    CHECK(timing.tick == 1);
    CHECK(timing.thread_count == 4);
    REQUIRE(timing.lanes.size() == 4);
    REQUIRE(timing.stages.size() == 2);
    CHECK(timing.stages[0].begin_ns <= timing.stages[0].end_ns);
    CHECK(timing.stages[0].end_ns <= timing.stages[1].begin_ns);
    CHECK(timing.stages[1].end_ns <= timing.apply_begin_ns);
    std::size_t first_events = 0;
    std::size_t second_events = 0;
    for (std::uint32_t worker = 0; worker < timing.lanes.size(); ++worker) {
        for (const strata::jobs::TimingEvent& event : timing.lanes[worker]) {
            CHECK(event.worker == worker);
            CHECK(event.begin_ns <= event.end_ns);
            const auto system = system_of_job_label(strata::jobs::JobLabel{event.label});
            REQUIRE(system.has_value());
            if (*system == 0) {
                ++first_events;
            } else if (*system == 1) {
                ++second_events;
            }
        }
    }
    const std::size_t chunk_count = world.archetype(1).chunk_count();
    CHECK(first_events == chunk_count + 1);
    CHECK(second_events == chunk_count + 1);

    pool.set_timing_enabled(false);
    scheduler.run(world, pool);
    CHECK(scheduler.last_tick_timing().tick == 1);
}

namespace {

int status_of_child(void (*action)()) {
    const pid_t child = fork();
    if (child == 0) {
        action();
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return status;
}

void record_commands_from_two_workers(bool carry_handle_across_buffers) {
    World world;
    register_all(world);
    world.create_with(Health{1});
    Scheduler scheduler;
    scheduler.add_system<Query<Read<Health>>>(
        world, "two_buffers", [carry_handle_across_buffers](SystemContext& context, auto&) {
            const CommandKey first_key{.system = context.system_index(), .loop = 0, .archetype = 0, .chunk = 0,
                                       .row = 0};
            const CommandKey second_key{.system = context.system_index(), .loop = 0, .archetype = 0, .chunk = 0,
                                        .row = 1};
            CommandBuffer& first = context.command_buffer_for_worker(0);
            CommandBuffer& second = context.command_buffer_for_worker(1);
            const PendingEntity in_first = first.at(first_key).create(Position{});
            const PendingEntity in_second = second.at(second_key).create(Position{});
            const PendingEntity target = carry_handle_across_buffers ? in_first : in_second;
            second.at(second_key).add(target, Health{2});
        });
    ThreadPool pool = make_pool(2);
    scheduler.run(world, pool);
    STRATA_ASSERT(world.entity_count() == 3);
}

void use_handle_in_its_own_buffer() { record_commands_from_two_workers(false); }
void carry_handle_to_another_buffer() { record_commands_from_two_workers(true); }

}

TEST_CASE("a pending entity handle carried to another worker's command buffer is rejected") {
    const int own = status_of_child(use_handle_in_its_own_buffer);
    REQUIRE(WIFEXITED(own));
    CHECK(WEXITSTATUS(own) == 0);
    const int carried = status_of_child(carry_handle_to_another_buffer);
    REQUIRE(WIFSIGNALED(carried));
    CHECK(WTERMSIG(carried) == SIGABRT);
}

TEST_CASE("pending entity handles carry the id of the buffer that created them") {
    World world;
    register_all(world);
    CommandBuffer standalone = world.make_command_buffer(7);
    CHECK(standalone.id() == 7);
    const PendingEntity created = standalone.at(CommandKey{0}).create(Position{});
    CHECK(created.buffer_id == 7);
    CHECK(created.local_index == 0);
    const CommandTarget target(created);
    CHECK(target.pending_buffer == 7);

    for (int index = 0; index < 20000; ++index) {
        world.create_with(Health{index}, Position{});
    }
    Scheduler scheduler;
    std::vector<std::uint32_t> mismatches;
    scheduler.add_system<Query<Read<Health>>, Commands>(
        world, "spawn_per_chunk", [&mismatches](SystemContext& context, auto& query, Commands& commands) {
            const std::size_t chunk_count = query.chunks(context.world()).size();
            std::vector<std::uint32_t> per_chunk(chunk_count, 0);
            query.for_each_chunk_parallel(context, [&](const auto& view) {
                const PendingEntity spawned = commands.at(view, 0).create(Position{});
                commands.at(view, 0).add(spawned, Health{-1});
                per_chunk[view.chunk_ordinal()] = spawned.buffer_id == view.worker_index() ? 0U : 1U;
            });
            mismatches.insert(mismatches.end(), per_chunk.begin(), per_chunk.end());
        });
    ThreadPool pool = make_pool(4);
    const std::size_t before = world.entity_count();
    scheduler.run(world, pool);
    REQUIRE(mismatches.size() > 1);
    CHECK(std::count(mismatches.begin(), mismatches.end(), 1U) == 0);
    CHECK(world.entity_count() == before + mismatches.size());
}
