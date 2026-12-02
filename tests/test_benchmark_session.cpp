#include <catch2/catch_test_macros.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "strata/baseline/workload_factory.h"
#include "strata/studio/benchmark_session.h"

namespace {

using strata::studio::BenchmarkProgress;
using strata::studio::BenchmarkRequest;
using strata::studio::BenchmarkSession;

std::filesystem::path scratch_directory(const std::string& name) {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_" + name + "_" + std::to_string(::getpid()));
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    return directory;
}

std::vector<std::string> read_lines(const std::filesystem::path& path) {
    std::ifstream stream(path);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(stream, line)) {
        lines.push_back(line);
    }
    return lines;
}

std::vector<std::string> split_fields(const std::string& line) {
    std::vector<std::string> fields;
    std::stringstream stream(line);
    std::string field;
    while (std::getline(stream, field, ',')) {
        fields.push_back(field);
    }
    return fields;
}

std::size_t column_header_index(const std::vector<std::string>& lines) {
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (!lines[index].starts_with("# ")) {
            return index;
        }
    }
    return lines.size();
}

BenchmarkProgress wait_until_finished(BenchmarkSession& session) {
    for (int attempt = 0; attempt < 6000; ++attempt) {
        const BenchmarkProgress progress = session.progress();
        if (!progress.running) {
            return progress;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return session.progress();
}

BenchmarkRequest small_request() {
    BenchmarkRequest request;
    request.workload = strata::sim::WorkloadId::w2_particles;
    request.architectures = {strata::sim::Architecture::oop, strata::sim::Architecture::strata};
    request.entities = {200};
    request.threads = {1, 2};
    request.warmup_ticks = 2;
    request.measured_ticks = 5;
    request.runs = 2;
    request.seed = 1;
    return request;
}

}

TEST_CASE("a request expands to one configuration per architecture and thread count") {
    const auto sweep = strata::studio::expand_benchmark_request(small_request());
    REQUIRE(sweep.has_value());
    REQUIRE(sweep->size() == 3);
    CHECK((*sweep)[0].architecture == strata::sim::Architecture::oop);
    CHECK((*sweep)[0].threads == 1);
    CHECK((*sweep)[1].architecture == strata::sim::Architecture::strata);
    CHECK((*sweep)[1].threads == 1);
    CHECK((*sweep)[2].threads == 2);
    CHECK(strata::studio::benchmark_file_name((*sweep)[2]) == "W2_strata_n200_t2.csv");

    BenchmarkRequest invalid = small_request();
    invalid.architectures.clear();
    CHECK_FALSE(strata::studio::expand_benchmark_request(invalid).has_value());
    invalid = small_request();
    invalid.entities.clear();
    CHECK_FALSE(strata::studio::expand_benchmark_request(invalid).has_value());
    invalid = small_request();
    invalid.measured_ticks = 0;
    CHECK_FALSE(strata::studio::expand_benchmark_request(invalid).has_value());
    invalid = small_request();
    invalid.threads = {1, 257};
    CHECK_FALSE(strata::studio::expand_benchmark_request(invalid).has_value());
    invalid.threads = {0};
    CHECK_FALSE(strata::studio::expand_benchmark_request(invalid).has_value());
}

TEST_CASE("a session without a factory refuses to start") {
    BenchmarkSession session(nullptr);
    CHECK_FALSE(session.can_run());
    CHECK_FALSE(session.start(small_request()).has_value());
}

TEST_CASE("exported csv files have the same structure as strata bench output") {
    BenchmarkSession session(&strata::baseline::create_workload);
    REQUIRE(session.start(small_request()).has_value());
    const BenchmarkProgress progress = wait_until_finished(session);
    REQUIRE(progress.error.empty());
    REQUIRE(progress.completed == 3);
    REQUIRE(session.results().size() == 3);

    const std::filesystem::path directory = scratch_directory("benchmark_export");
    const auto written = session.export_csv((directory / "panel").string());
    REQUIRE(written.has_value());
    REQUIRE(written->size() == 3);

    for (const std::string& panel_path : *written) {
        const std::string name = std::filesystem::path(panel_path).filename().string();
        const auto first_underscore = name.find('_');
        const auto second_underscore = name.find('_', first_underscore + 1);
        const std::string workload = name.substr(0, first_underscore);
        const std::string arch = name.substr(first_underscore + 1, second_underscore - first_underscore - 1);
        const auto entities_start = name.find("_n") + 2;
        const auto threads_start = name.find("_t");
        const std::string entities = name.substr(entities_start, threads_start - entities_start);
        const std::string threads = name.substr(threads_start + 2, name.size() - threads_start - 6);

        const std::filesystem::path cli_path = directory / ("cli_" + name);
        const std::string command = std::string("\"") + STRATA_EXECUTABLE + "\" bench " + workload + " --arch " + arch +
                                    " --entities " + entities + " --threads " + threads +
                                    " --warmup 2 --ticks 5 --runs 2 --seed 1 --out \"" + cli_path.string() +
                                    "\" >/dev/null 2>&1";
        const int status = std::system(command.c_str());
        REQUIRE((WIFEXITED(status) && WEXITSTATUS(status) == 0));

        const std::vector<std::string> panel_lines = read_lines(panel_path);
        const std::vector<std::string> cli_lines = read_lines(cli_path);
        const std::size_t header = column_header_index(panel_lines);
        REQUIRE(header == column_header_index(cli_lines));
        REQUIRE(header + 1 < panel_lines.size());
        for (std::size_t index = 0; index <= header; ++index) {
            CHECK(panel_lines[index] == cli_lines[index]);
        }
        CHECK(panel_lines[header] == "run,tick,entities,tick_ms");
        REQUIRE(panel_lines.size() == cli_lines.size());
        for (std::size_t index = header + 1; index < panel_lines.size(); ++index) {
            const std::vector<std::string> panel_fields = split_fields(panel_lines[index]);
            const std::vector<std::string> cli_fields = split_fields(cli_lines[index]);
            REQUIRE(panel_fields.size() == 4);
            REQUIRE(cli_fields.size() == 4);
            CHECK(panel_fields[0] == cli_fields[0]);
            CHECK(panel_fields[1] == cli_fields[1]);
            CHECK(panel_fields[2] == cli_fields[2]);
        }
    }
}

TEST_CASE("cancelling a sweep stops it before every configuration has finished") {
    BenchmarkSession session(&strata::baseline::create_workload);
    BenchmarkRequest request = small_request();
    request.entities = {20000};
    request.warmup_ticks = 0;
    request.measured_ticks = 100000;
    request.runs = 50;
    REQUIRE(session.start(request).has_value());
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    session.cancel();
    const BenchmarkProgress progress = wait_until_finished(session);
    CHECK(progress.error == "cancelled");
    CHECK(progress.completed < progress.total);
}

TEST_CASE("loaded results replace the sweep and appear in the snapshot") {
    BenchmarkSession session(&strata::baseline::create_workload);
    std::vector<strata::sim::BenchResult> results(2);
    results[0].settings.entities = 10;
    results[1].settings.entities = 20;
    const std::uint64_t before = session.generation();
    session.load_results(std::move(results));
    CHECK(session.generation() > before);
    CHECK(session.results().size() == 2);
    CHECK(session.progress().completed == 2);
    CHECK_FALSE(session.progress().running);
}
