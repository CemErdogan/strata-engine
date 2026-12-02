#include <atomic>
#include <cstddef>
#include <cstdint>
#include <latch>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "strata/jobs/task.h"
#include "strata/jobs/work_deque.h"

using strata::jobs::StealStatus;
using strata::jobs::Task;
using strata::jobs::WorkDeque;

namespace {

std::size_t index_of(const std::vector<Task>& tasks, const Task* task) {
    return static_cast<std::size_t>(task - tasks.data());
}

}

TEST_CASE("the owner pops last in first out and thieves steal first in first out") {
    std::vector<Task> tasks(4);
    WorkDeque deque(4);
    CHECK(deque.appears_empty());
    CHECK(deque.pop() == nullptr);
    CHECK(deque.steal().status == StealStatus::empty);
    for (Task& task : tasks) {
        deque.push(&task);
    }
    CHECK_FALSE(deque.appears_empty());
    const auto stolen = deque.steal();
    REQUIRE(stolen.status == StealStatus::taken);
    CHECK(stolen.task == &tasks[0]);
    CHECK(deque.pop() == &tasks[3]);
    CHECK(deque.pop() == &tasks[2]);
    CHECK(deque.steal().task == &tasks[1]);
    CHECK(deque.pop() == nullptr);
    CHECK(deque.steal().status == StealStatus::empty);
    CHECK(deque.appears_empty());
}

TEST_CASE("growth keeps every queued task in order") {
    std::vector<Task> tasks(1000);
    WorkDeque deque(2);
    for (std::size_t index = 0; index < 10; ++index) {
        deque.push(&tasks[index]);
    }
    for (std::size_t index = 0; index < 4; ++index) {
        CHECK(deque.steal().task == &tasks[index]);
    }
    for (std::size_t index = 10; index < tasks.size(); ++index) {
        deque.push(&tasks[index]);
    }
    CHECK(deque.capacity() >= 996);
    CHECK(deque.retired_buffer_count() > 0);
    for (std::size_t index = tasks.size(); index > 4; --index) {
        CHECK(deque.pop() == &tasks[index - 1]);
    }
    CHECK(deque.pop() == nullptr);
}

TEST_CASE("the last element goes to exactly one of the owner and a thief") {
    Task task;
    for (int round = 0; round < 2000; ++round) {
        WorkDeque deque(2);
        deque.push(&task);
        std::latch start(2);
        std::atomic<int> taken{0};
        std::thread thief([&] {
            start.arrive_and_wait();
            if (deque.steal().status == StealStatus::taken) {
                taken.fetch_add(1);
            }
        });
        start.arrive_and_wait();
        if (deque.pop() != nullptr) {
            taken.fetch_add(1);
        }
        thief.join();
        REQUIRE(taken.load() == 1);
        REQUIRE(deque.appears_empty());
    }
}

TEST_CASE("concurrent steals against pushes, pops and growth take every task exactly once") {
    constexpr std::size_t task_count = 60000;
    constexpr int thief_count = 3;
    std::vector<Task> tasks(task_count);
    std::vector<std::atomic<std::uint8_t>> taken(task_count);
    WorkDeque deque(2);
    std::atomic<bool> owner_done{false};
    std::latch start(thief_count + 1);
    std::vector<std::thread> thieves;
    for (int thief = 0; thief < thief_count; ++thief) {
        thieves.emplace_back([&] {
            start.arrive_and_wait();
            while (true) {
                const auto result = deque.steal();
                if (result.status == StealStatus::taken) {
                    taken[index_of(tasks, result.task)].fetch_add(1, std::memory_order_relaxed);
                } else if (result.status == StealStatus::empty &&
                           owner_done.load(std::memory_order_acquire)) {
                    break;
                }
            }
        });
    }
    start.arrive_and_wait();
    for (std::size_t index = 0; index < task_count; ++index) {
        deque.push(&tasks[index]);
        if (index % 3 == 2) {
            if (Task* task = deque.pop()) {
                taken[index_of(tasks, task)].fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    while (Task* task = deque.pop()) {
        taken[index_of(tasks, task)].fetch_add(1, std::memory_order_relaxed);
    }
    owner_done.store(true, std::memory_order_release);
    for (std::thread& thief : thieves) {
        thief.join();
    }
    std::size_t exactly_once = 0;
    for (const auto& count : taken) {
        exactly_once += count.load() == 1 ? 1 : 0;
    }
    CHECK(exactly_once == task_count);
    CHECK(deque.appears_empty());
    CHECK(deque.capacity() > 2);
}
