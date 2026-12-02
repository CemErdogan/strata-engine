#include <catch2/catch_test_macros.hpp>

#include <string>

#include "strata/core/log_buffer.h"
#include "strata/core/sample_window.h"
#include "strata/core/stopwatch.h"

TEST_CASE("sample window percentiles use nearest rank") {
    strata::core::SampleWindow window(100);
    for (int value = 1; value <= 100; ++value) {
        window.push(static_cast<double>(value));
    }
    const strata::core::SampleSummary summary = window.summary();
    CHECK(summary.count == 100);
    CHECK(summary.p50 == 50.0);
    CHECK(summary.p95 == 95.0);
    CHECK(summary.p99 == 99.0);
    CHECK(summary.max == 100.0);
    CHECK(summary.mean == 50.5);
    CHECK(window.latest() == 100.0);
}

TEST_CASE("sample window keeps only the newest samples in order") {
    strata::core::SampleWindow window(3);
    for (int value = 1; value <= 5; ++value) {
        window.push(static_cast<double>(value));
    }
    std::vector<float> ordered;
    window.copy_oldest_first(ordered);
    REQUIRE(ordered.size() == 3);
    CHECK(ordered[0] == 3.0F);
    CHECK(ordered[1] == 4.0F);
    CHECK(ordered[2] == 5.0F);
    window.clear();
    CHECK(window.size() == 0);
    CHECK(window.summary().count == 0);
}

TEST_CASE("log buffer evicts the oldest entries and numbers entries monotonically") {
    strata::core::LogBuffer log(2);
    log.write(strata::core::LogSeverity::info, "first");
    log.write(strata::core::LogSeverity::warn, "second");
    log.write(strata::core::LogSeverity::error, "third");
    const auto entries = log.snapshot();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].message == "second");
    CHECK(entries[0].sequence == 1);
    CHECK(entries[1].severity == strata::core::LogSeverity::error);
    CHECK(log.total_written() == 3);
    log.clear();
    CHECK(log.snapshot().empty());
}

TEST_CASE("stopwatch measures non-negative elapsed time") {
    strata::core::Stopwatch watch;
    CHECK(watch.elapsed_ms() >= 0.0);
    CHECK(watch.lap_ms() >= 0.0);
}
