#include <array>
#include <atomic>
#include <cstdint>
#include <latch>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "strata/jobs/thread_pool.h"
#include "strata/jobs/timing_ring.h"

using strata::jobs::IndexRange;
using strata::jobs::JobLabel;
using strata::jobs::PoolOptions;
using strata::jobs::ThreadPool;
using strata::jobs::TimingEvent;
using strata::jobs::TimingRing;

namespace {

TimingEvent synthetic_event(std::uint64_t index, std::uint32_t worker) {
    return TimingEvent{static_cast<std::uint32_t>(index), worker, index * 3, index * 3 + 1};
}

std::uint64_t count_label(const ThreadPool& pool, std::uint32_t label, bool& workers_match) {
    std::uint64_t count = 0;
    std::vector<TimingEvent> events(1 << 15);
    for (std::uint32_t worker = 0; worker < pool.thread_count(); ++worker) {
        std::uint64_t cursor = 0;
        const auto result = pool.timing_ring(worker).read(cursor, events);
        for (std::size_t index = 0; index < result.copied; ++index) {
            workers_match = workers_match && events[index].worker == worker;
            workers_match = workers_match && events[index].end_ns >= events[index].begin_ns;
            count += events[index].label == label ? 1 : 0;
        }
    }
    return count;
}

}

TEST_CASE("a ring returns recorded events in order and reports overwritten ones as dropped") {
    TimingRing ring(3);
    CHECK(ring.capacity() == 8);
    for (std::uint64_t index = 0; index < 5; ++index) {
        ring.record(synthetic_event(index, 2));
    }
    std::array<TimingEvent, 16> out{};
    std::uint64_t cursor = 0;
    auto result = ring.read(cursor, out);
    CHECK(result.copied == 5);
    CHECK(result.dropped == 0);
    CHECK(cursor == 5);
    CHECK(out[4].label == 4);
    CHECK(out[4].worker == 2);
    CHECK(out[4].begin_ns == 12);

    for (std::uint64_t index = 5; index < 25; ++index) {
        ring.record(synthetic_event(index, 2));
    }
    result = ring.read(cursor, out);
    CHECK(result.dropped == 12);
    CHECK(result.copied == 8);
    CHECK(out[0].label == 17);
    CHECK(out[7].label == 24);
    CHECK(cursor == ring.written());

    std::array<TimingEvent, 2> small{};
    ring.record(synthetic_event(25, 2));
    ring.record(synthetic_event(26, 2));
    ring.record(synthetic_event(27, 2));
    result = ring.read(cursor, small);
    CHECK(result.copied == 2);
    CHECK(small[1].label == 26);
    result = ring.read(cursor, small);
    CHECK(result.copied == 1);
    CHECK(small[0].label == 27);
}

TEST_CASE("a reader never sees a torn event while writers overwrite their rings") {
    constexpr std::uint32_t writer_count = 4;
    constexpr std::uint64_t events_per_writer = 100000;
    std::vector<std::unique_ptr<TimingRing>> rings;
    for (std::uint32_t writer = 0; writer < writer_count; ++writer) {
        rings.push_back(std::make_unique<TimingRing>(5));
    }
    std::atomic<std::uint32_t> writers_done{0};
    std::latch start(writer_count + 1);
    std::vector<std::thread> writers;
    for (std::uint32_t writer = 0; writer < writer_count; ++writer) {
        writers.emplace_back([&, writer] {
            start.arrive_and_wait();
            for (std::uint64_t index = 0; index < events_per_writer; ++index) {
                rings[writer]->record(synthetic_event(index, writer));
            }
            writers_done.fetch_add(1, std::memory_order_release);
        });
    }
    std::uint64_t torn = 0;
    std::uint64_t out_of_order = 0;
    std::uint64_t accounted = 0;
    std::uint64_t copied_total = 0;
    std::array<std::uint64_t, writer_count> cursors{};
    std::array<std::int64_t, writer_count> last_label{};
    last_label.fill(-1);
    std::array<TimingEvent, 7> out{};
    start.arrive_and_wait();
    bool finished = false;
    while (!finished) {
        finished = writers_done.load(std::memory_order_acquire) == writer_count;
        for (std::uint32_t writer = 0; writer < writer_count; ++writer) {
            const auto result = rings[writer]->read(cursors[writer], out);
            accounted += result.copied + result.dropped;
            copied_total += result.copied;
            for (std::size_t index = 0; index < result.copied; ++index) {
                const TimingEvent& event = out[index];
                const bool consistent = event.worker == writer &&
                                        event.begin_ns == std::uint64_t{event.label} * 3 &&
                                        event.end_ns == event.begin_ns + 1;
                torn += consistent ? 0 : 1;
                out_of_order += static_cast<std::int64_t>(event.label) > last_label[writer] ? 0 : 1;
                last_label[writer] = event.label;
            }
        }
    }
    for (std::thread& writer : writers) {
        writer.join();
    }
    for (std::uint32_t writer = 0; writer < writer_count; ++writer) {
        while (cursors[writer] < rings[writer]->written()) {
            const auto result = rings[writer]->read(cursors[writer], out);
            accounted += result.copied + result.dropped;
            copied_total += result.copied;
        }
    }
    CHECK(torn == 0);
    CHECK(out_of_order == 0);
    CHECK(accounted == writer_count * events_per_writer);
    CHECK(copied_total > 0);
}

TEST_CASE("the pool records one event per leaf and nothing while recording is off") {
    for (std::uint32_t threads : {1u, 4u}) {
        ThreadPool pool(threads);
        CHECK(pool.timing_enabled());
        pool.parallel_for(IndexRange{0, 100}, 1, [](IndexRange, std::uint32_t) {}, JobLabel{7});
        bool workers_match = true;
        CHECK(count_label(pool, 7, workers_match) == 100);
        CHECK(workers_match);

        pool.set_timing_enabled(false);
        pool.parallel_for(IndexRange{0, 50}, 1, [](IndexRange, std::uint32_t) {}, JobLabel{9});
        CHECK(count_label(pool, 9, workers_match) == 0);
    }
    PoolOptions options;
    options.thread_count = 3;
    options.record_timing = false;
    ThreadPool quiet(options);
    quiet.parallel_for(IndexRange{0, 20}, 1, [](IndexRange, std::uint32_t) {}, JobLabel{3});
    bool workers_match = true;
    CHECK(count_label(quiet, 3, workers_match) == 0);
}
