#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

using Catch::Matchers::ContainsSubstring;

struct CommandResult {
    int exit_code = -1;
    std::string out;
    std::string err;
};

std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

CommandResult run_program(const char* program, const std::string& arguments) {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_test_verify_cli_" + std::to_string(::getpid()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path out_path = directory / "stdout.txt";
    const std::filesystem::path err_path = directory / "stderr.txt";
    const std::string command = std::string("\"") + program + "\" " + arguments + " >\"" + out_path.string() +
                                "\" 2>\"" + err_path.string() + "\"";
    const int status = std::system(command.c_str());
    CommandResult result;
    result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    result.out = read_file(out_path);
    result.err = read_file(err_path);
    return result;
}

std::size_t count_lines(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    for (std::size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) {
        ++count;
    }
    return count;
}

}

TEST_CASE("verify-determinism passes and exits zero when every thread count agrees") {
    for (const char* scene : {"swarm", "particles"}) {
        INFO(scene);
        const CommandResult result = run_program(
            STRATA_EXECUTABLE, std::string("verify-determinism ") + scene +
                                   " --ticks 15 --seeds 2 --threads 1,2,8,14 --entities 1500");
        CHECK(result.exit_code == 0);
        CHECK(count_lines(result.out, "result=identical") == 2);
        CHECK_THAT(result.out, ContainsSubstring("seed=1 ticks=15 threads=1,2,8,14"));
        CHECK_THAT(result.out, ContainsSubstring("seed=2 ticks=15 threads=1,2,8,14"));
        CHECK_THAT(result.out, ContainsSubstring("verdict=identical scene=" + std::string(scene) + " entities=1500"));
    }
}

TEST_CASE("the test driver without a perturbation agrees with the executable") {
    const CommandResult result =
        run_program(STRATA_VERIFY_DRIVER, "verify-determinism swarm --ticks 10 --seeds 1 --threads 1,8 --entities 1200");
    CHECK(result.exit_code == 0);
    CHECK_THAT(result.out, ContainsSubstring("verdict=identical"));
}

TEST_CASE("an induced mismatch names the first diverging seed, thread count and tick and exits non-zero") {
    const CommandResult result = run_program(
        STRATA_VERIFY_DRIVER, "verify-determinism swarm --ticks 15 --seeds 3 --threads 1,2,8 --entities 1500 "
                              "--perturb-seed 2 --perturb-threads 8 --perturb-tick 6");
    CHECK(result.exit_code == 4);
    CHECK(count_lines(result.out, "result=identical") == 2);
    CHECK_THAT(result.out, ContainsSubstring("seed=2 ticks=15 threads=1,2,8 result=diverged diverging_threads=8 "
                                             "first_diverging_tick=7"));
    CHECK_THAT(result.out, ContainsSubstring("verdict=diverged"));
    CHECK_THAT(result.out,
               ContainsSubstring("first_diverging_seed=2 first_diverging_threads=8 first_diverging_tick=7"));

    const CommandResult particles = run_program(
        STRATA_VERIFY_DRIVER, "verify-determinism particles --ticks 12 --seeds 1 --threads 1,4 --entities 1500 "
                              "--perturb-seed 1 --perturb-threads 4 --perturb-tick 0");
    CHECK(particles.exit_code == 4);
    CHECK_THAT(particles.out, ContainsSubstring("first_diverging_seed=1 first_diverging_threads=4 first_diverging_tick=1"));
}

TEST_CASE("verify-determinism rejects incomplete or malformed arguments") {
    const char* const usage_errors[] = {
        "verify-determinism",
        "verify-determinism nosuchscene --ticks 5 --seeds 1 --threads 1",
        "verify-determinism swarm --seeds 1 --threads 1",
        "verify-determinism swarm --ticks 5 --threads 1",
        "verify-determinism swarm --ticks 5 --seeds 1",
        "verify-determinism swarm --ticks 5 --seeds 0 --threads 1",
        "verify-determinism swarm --ticks 5 --seeds 1 --threads 1,,2",
        "verify-determinism swarm --ticks 5 --seeds 1 --threads 0",
        "verify-determinism swarm --ticks 5 --seeds 1 --threads 1,257",
        "verify-determinism swarm --ticks 5 --seeds 1 --threads 1 --bogus 3",
        "verify-determinism swarm --ticks 5 --seeds 1 --threads 1 --entities 0",
    };
    for (const char* arguments : usage_errors) {
        INFO(arguments);
        const CommandResult result = run_program(STRATA_EXECUTABLE, arguments);
        CHECK(result.exit_code == 2);
        CHECK(std::count(result.err.begin(), result.err.end(), '\n') == 1);
        CHECK(result.out.empty());
    }
}
