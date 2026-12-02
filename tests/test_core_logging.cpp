#include <catch2/catch_test_macros.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <thread>
#include <vector>

#include "strata/core/assertion.h"
#include "strata/core/log_buffer.h"
#include "strata/core/logger.h"

using namespace strata::core;

TEST_CASE("Logger formats messages and respects the minimum severity") {
    LogBuffer buffer;
    Logger logger(buffer, LogSeverity::info);
    logger.trace("hidden {}", 1);
    logger.debug("hidden {}", 2);
    logger.info("tick {} hash {:#x}", 12, 255U);
    logger.warn("name {}", "core");
    logger.error("plain");
    const std::vector<LogEntry> entries = buffer.snapshot();
    REQUIRE(entries.size() == 3);
    CHECK(entries[0].severity == LogSeverity::info);
    CHECK(entries[0].message == "tick 12 hash 0xff");
    CHECK(entries[1].message == "name core");
    CHECK(entries[2].severity == LogSeverity::error);
}

TEST_CASE("Logger minimum can be lowered at runtime") {
    LogBuffer buffer;
    Logger logger(buffer, LogSeverity::warn);
    CHECK_FALSE(logger.enabled(LogSeverity::info));
    logger.set_minimum(LogSeverity::trace);
    CHECK(logger.enabled(LogSeverity::trace));
    logger.trace("now visible");
    CHECK(buffer.total_written() == 1);
    logger.write(LogSeverity::debug, "direct");
    CHECK(buffer.snapshot().back().message == "direct");
}

TEST_CASE("Logger accepts concurrent writers") {
    LogBuffer buffer(100000);
    Logger logger(buffer, LogSeverity::trace);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&logger, t] {
            for (int i = 0; i < 500; ++i) {
                logger.info("thread {} message {}", t, i);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    CHECK(buffer.total_written() == 2000);
}

namespace {

int run_in_child(void (*action)()) {
    const pid_t child = fork();
    if (child == 0) {
        action();
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return status;
}

void failing_assertion() { STRATA_ASSERT(1 + 1 == 3); }
void failing_assertion_with_message() { STRATA_ASSERT_MSG(false, "explained"); }
void passing_assertion() { STRATA_ASSERT(1 + 1 == 2); }

}

TEST_CASE("assertions abort in every build type and pass silently when true") {
    int status = run_in_child(failing_assertion);
    REQUIRE(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == SIGABRT);
    status = run_in_child(failing_assertion_with_message);
    REQUIRE(WIFSIGNALED(status));
    CHECK(WTERMSIG(status) == SIGABRT);
    status = run_in_child(passing_assertion);
    REQUIRE(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 0);
}
