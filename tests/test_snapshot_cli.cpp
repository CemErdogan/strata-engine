#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <nlohmann/json.hpp>

#include <sys/wait.h>
#include <unistd.h>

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
        std::filesystem::temp_directory_path() / ("strata_test_snapshot_cli_" + std::to_string(::getpid()));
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

std::string header_json(const std::vector<std::string>& lines, const std::string& prefix) {
    for (const std::string& line : lines) {
        if (line.rfind(prefix, 0) == 0) {
            return line.substr(prefix.size());
        }
    }
    return {};
}

}

TEST_CASE("snapshot-bench writes the bench header convention and one row per measured tick") {
    const std::filesystem::path csv = scratch_directory() / "snapshot.csv";
    const CommandResult result =
        run_strata("snapshot-bench W4 --entities 1500 --mode dirty --threads 2 --warmup 10 --ticks 6 --runs 2 "
                   "--changed-percent 25 --window 4 --ring 6 --out \"" +
                   csv.string() + "\"");
    REQUIRE(result.exit_code == 0);
    CHECK_THAT(result.out, Catch::Matchers::StartsWith("workload=W4 mode=dirty entities=1500 threads=2 "
                                                       "changed_percent=25 window=4 ring=6 runs=2 ticks=6"));
    CHECK_THAT(result.out, Catch::Matchers::ContainsSubstring("rollback_median_ms="));
    CHECK_THAT(result.out, Catch::Matchers::ContainsSubstring("budget_ms=16.667"));

    const std::vector<std::string> lines = split_lines(read_file(csv));
    REQUIRE(lines.size() > 12);
    CHECK(lines[0] == "# strata-snapshot-csv format=1");
    const nlohmann::json settings = nlohmann::json::parse(header_json(lines, "# snapshot-json: "));
    CHECK(settings["workload"] == "W4");
    CHECK(settings["mode"] == "dirty");
    CHECK(settings["changed_percent"] == 25);
    CHECK(settings["window"] == 4);
    CHECK(settings["threads"] == 2);
    const nlohmann::json pool = nlohmann::json::parse(header_json(lines, "# pool-json: "));
    CHECK(pool["reserved_bytes"].get<std::size_t>() > 0);

    std::string info_text;
    bool inside_info = false;
    std::size_t header_line = 0;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const std::string& line = lines[index];
        if (line == "# info-json-end") {
            inside_info = false;
        } else if (inside_info) {
            info_text += line.substr(2) + "\n";
        } else if (line == "# info-json-begin") {
            inside_info = true;
        } else if (line.rfind("#", 0) != 0) {
            header_line = index;
            break;
        }
    }
    const nlohmann::json info = nlohmann::json::parse(info_text);
    CHECK(info.contains("machine"));
    CHECK(lines[header_line] ==
          "run,tick,entities,step_ms,snapshot_ms,copied_bytes,copied_table_bytes,referenced_bytes,slot_bytes,"
          "copied_columns,referenced_columns,chunks,dirty_chunks,dirty_chunk_ratio,restore_ms,resimulate_ms,"
          "rollback_ms");
    CHECK(lines.size() - header_line - 1 == 12);
}

TEST_CASE("snapshot-bench measures W3 with a rollback window") {
    const std::filesystem::path csv = scratch_directory() / "snapshot_w3.csv";
    const CommandResult result =
        run_strata("snapshot-bench W3 --entities 800 --mode dirty --threads 2 --warmup 8 --ticks 4 --runs 1 "
                   "--changed-percent 50 --window 4 --ring 6 --out \"" +
                   csv.string() + "\"");
    INFO(result.err);
    REQUIRE(result.exit_code == 0);
    CHECK_THAT(result.out, Catch::Matchers::StartsWith("workload=W3 mode=dirty entities=800 threads=2 "));
}

TEST_CASE("snapshot-bench rejects bad options with a usage error") {
    const std::string out = " --out \"" + (scratch_directory() / "bad.csv").string() + "\"";
    CHECK(run_strata("snapshot-bench W2 --entities 100 --mode half" + out).exit_code == 2);
    CHECK(run_strata("snapshot-bench W5 --entities 100 --mode full" + out).exit_code == 2);
    CHECK(run_strata("snapshot-bench W2 --mode full" + out).exit_code == 2);
    CHECK(run_strata("snapshot-bench W2 --entities 100 --mode full --changed-percent 0" + out).exit_code == 2);
    CHECK(run_strata("snapshot-bench W2 --entities 100 --mode full --window 8 --ring 8" + out).exit_code == 2);
    CHECK(run_strata("snapshot-bench W2 --entities 100 --mode full --window 8 --warmup 4" + out).exit_code == 2);
}
