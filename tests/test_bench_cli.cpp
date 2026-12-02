#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <nlohmann/json.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct CommandResult {
    int exit_code = -1;
    std::string out;
    std::string err;
};

std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

std::filesystem::path scratch_directory() {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_test_bench_cli_" + std::to_string(::getpid()));
    std::filesystem::create_directories(directory);
    return directory;
}

CommandResult run_strata(const std::string& arguments) {
    const std::filesystem::path directory = scratch_directory();
    const std::filesystem::path out_path = directory / "stdout.txt";
    const std::filesystem::path err_path = directory / "stderr.txt";
    const std::string command = std::string("\"") + STRATA_EXECUTABLE + "\" " + arguments + " >\"" +
                                out_path.string() + "\" 2>\"" + err_path.string() + "\"";
    const int status = std::system(command.c_str());
    CommandResult result;
    result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    result.out = read_file(out_path);
    result.err = read_file(err_path);
    return result;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        lines.push_back(line);
    }
    return lines;
}

}

TEST_CASE("bench writes a pandas friendly csv with an embedded info block") {
    const std::filesystem::path csv = scratch_directory() / "bench.csv";
    const CommandResult result = run_strata("bench W2 --arch oop --entities 200 --threads 4 --warmup 2 --ticks 5 --runs 2 --out \"" +
                                            csv.string() + "\"");
    REQUIRE(result.exit_code == 0);
    CHECK_THAT(result.out, Catch::Matchers::StartsWith("workload=W2 arch=oop entities=200 threads=4 runs=2 ticks=5 median_ms="));
    CHECK_THAT(result.out, Catch::Matchers::ContainsSubstring("ns_per_entity="));

    const std::vector<std::string> lines = split_lines(read_file(csv));
    REQUIRE(lines.size() > 12);
    CHECK(lines[0] == "# strata-bench-csv format=1");
    std::string info_text;
    bool inside_info = false;
    std::size_t header_line = 0;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const std::string& line = lines[index];
        if (line == "# info-json-end") {
            inside_info = false;
        } else if (inside_info) {
            REQUIRE(line.starts_with("# "));
            info_text += line.substr(2) + "\n";
        } else if (line == "# info-json-begin") {
            inside_info = true;
        } else if (!line.starts_with("#")) {
            header_line = index;
            break;
        }
    }
    const nlohmann::json info = nlohmann::json::parse(info_text);
    CHECK(info.contains("machine"));
    CHECK(info.contains("compiler"));
    CHECK(lines[header_line] == "run,tick,entities,tick_ms");
    std::size_t rows = 0;
    for (std::size_t index = header_line + 1; index < lines.size(); ++index) {
        if (lines[index].empty()) {
            continue;
        }
        std::istringstream row(lines[index]);
        std::string run;
        std::string tick;
        std::string entities;
        std::string tick_ms;
        REQUIRE(std::getline(row, run, ','));
        REQUIRE(std::getline(row, tick, ','));
        REQUIRE(std::getline(row, entities, ','));
        REQUIRE(std::getline(row, tick_ms, ','));
        CHECK(entities == "200");
        CHECK(std::stod(tick_ms) >= 0.0);
        ++rows;
    }
    CHECK(rows == 10);
    bool found_settings = false;
    for (const std::string& line : lines) {
        if (line.starts_with("# bench-json: ")) {
            const nlohmann::json settings = nlohmann::json::parse(line.substr(14));
            CHECK(settings["threads"] == 4);
            CHECK(settings["arch"] == "oop");
            CHECK(settings["workload"] == "W2");
            found_settings = true;
        }
    }
    CHECK(found_settings);
}

TEST_CASE("bench runs every workload on every architecture") {
    const std::filesystem::path csv = scratch_directory() / "all.csv";
    for (const std::string workload : {"W1", "W2", "W3", "W4"}) {
        for (const std::string arch : {"oop", "entt", "strata"}) {
            const CommandResult result = run_strata("bench " + workload + " --arch " + arch +
                                                    " --entities 300 --warmup 1 --ticks 3 --runs 1 --out \"" +
                                                    csv.string() + "\"");
            INFO(workload << " " << arch << ": " << result.err);
            CHECK(result.exit_code == 0);
        }
    }
}

TEST_CASE("bench records the heap order and limits the shuffled heap to the object-oriented baseline") {
    const std::filesystem::path csv = scratch_directory() / "heap.csv";
    const std::string tail = " --entities 300 --warmup 1 --ticks 3 --runs 1 --out \"" + csv.string() + "\"";
    const CommandResult shuffled = run_strata("bench W2 --arch oop --heap shuffled" + tail);
    INFO(shuffled.err);
    REQUIRE(shuffled.exit_code == 0);
    bool found_settings = false;
    std::ifstream file(csv);
    for (std::string line; std::getline(file, line);) {
        if (line.starts_with("# bench-json: ")) {
            const nlohmann::json settings = nlohmann::json::parse(line.substr(14));
            CHECK(settings["heap"] == "shuffled");
            CHECK(settings["label"] == "OOP-shuffled");
            found_settings = true;
        }
    }
    CHECK(found_settings);
    CHECK(run_strata("bench W2 --arch strata --heap shuffled" + tail).exit_code != 0);
    CHECK(run_strata("bench W2 --arch oop --heap aged" + tail).exit_code != 0);
}

namespace {

nlohmann::json bench_settings_of(const std::filesystem::path& csv) {
    std::ifstream file(csv);
    for (std::string line; std::getline(file, line);) {
        if (line.starts_with("# bench-json: ")) {
            return nlohmann::json::parse(line.substr(14));
        }
    }
    return nlohmann::json{};
}

}

TEST_CASE("bench records the iteration strategy and limits the variants to W2") {
    const std::filesystem::path csv = scratch_directory() / "iteration.csv";
    const std::string tail = " --entities 300 --warmup 1 --ticks 3 --runs 1 --out \"" + csv.string() + "\"";
    struct Expected {
        std::string command;
        std::string iteration;
        std::string label;
    };
    const std::array<Expected, 7> cases = {{
        {"bench W2 --arch entt --iteration group", "group", "EnTT-group"},
        {"bench W2 --arch entt --iteration view", "view", "EnTT"},
        {"bench W2 --arch entt", "view", "EnTT"},
        {"bench W2 --arch strata --threads 2 --iteration fused", "fused", "Strata-2-fused"},
        {"bench W2 --arch strata --threads 2 --iteration split", "split", "Strata-2"},
        {"bench W2 --arch strata --threads 2", "split", "Strata-2"},
        {"bench W2 --arch oop", "object", "OOP"},
    }};
    for (const Expected& expected : cases) {
        std::filesystem::remove(csv);
        const CommandResult result = run_strata(expected.command + tail);
        INFO(expected.command << ": " << result.err);
        REQUIRE(result.exit_code == 0);
        const nlohmann::json settings = bench_settings_of(csv);
        REQUIRE(settings.is_object());
        CHECK(settings["iteration"] == expected.iteration);
        std::string variant_suffix;
        if (settings["arch"] == "strata" && settings["merge"] == "unordered") {
            variant_suffix = "-unordered";
        } else if (settings["arch"] == "strata" && settings["contact_order"] == "pair") {
            variant_suffix = "-pairorder";
        }
        CHECK(settings["label"] == expected.label + variant_suffix);
    }
    CHECK(run_strata("bench W1 --arch entt --iteration group" + tail).exit_code == 2);
    CHECK(run_strata("bench W4 --arch strata --iteration fused" + tail).exit_code == 2);
    CHECK(run_strata("bench W1 --arch strata --iteration split" + tail).exit_code == 0);
    CHECK(run_strata("bench W2 --arch strata --iteration group" + tail).exit_code == 2);
    CHECK(run_strata("bench W2 --arch entt --iteration fused" + tail).exit_code == 2);
    CHECK(run_strata("bench W2 --arch oop --iteration view" + tail).exit_code == 2);
    CHECK(run_strata("bench W2 --arch entt --iteration chunked" + tail).exit_code == 2);
}

TEST_CASE("bench rejects malformed command lines with the usage exit code") {
    const std::string tail = " --entities 10 --ticks 2 --out /dev/null";
    CHECK(run_strata("bench W2 --arch nope" + tail).exit_code == 2);
    CHECK(run_strata("bench W9 --arch oop" + tail).exit_code == 2);
    CHECK(run_strata("bench W2 --arch oop --ticks 2 --out /dev/null").exit_code == 2);
    CHECK(run_strata("bench W2 --arch oop --entities 10 --ticks 2").exit_code == 2);
    CHECK(run_strata("bench W2 --arch oop --entities 10 --ticks 0 --out /dev/null").exit_code == 2);
    CHECK(run_strata("bench W2 --arch oop --entities 10 --threads 0 --ticks 2 --out /dev/null").exit_code == 2);
    CHECK(run_strata("bench W2 --arch oop --entities 10 --threads 257 --ticks 2 --out /dev/null").exit_code == 2);
    CHECK(run_strata("bench W2 --arch strata --entities 10 --threads 256 --ticks 1 --out /dev/null").exit_code == 0);
    CHECK(run_strata("bench W2 --arch oop --bogus 1" + tail).exit_code == 2);
}
