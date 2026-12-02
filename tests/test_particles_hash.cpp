#include <catch2/catch_test_macros.hpp>

#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

struct RunOutput {
    int status = -1;
    std::string text;
};

RunOutput run_particles(const std::string& arguments) {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_test_particles_" + std::to_string(::getpid()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path out_path = directory / "stdout.txt";
    const std::string command = std::string("\"") + STRATA_EXECUTABLE + "\" run particles --headless --print-hash " +
                                arguments + " >\"" + out_path.string() + "\"";
    RunOutput output;
    output.status = std::system(command.c_str());
    output.text = read_file(out_path);
    return output;
}

std::string hash_line(const RunOutput& output) {
    REQUIRE(output.status == 0);
    const std::size_t start = output.text.find("state_hash=");
    REQUIRE(start != std::string::npos);
    const std::string line = output.text.substr(start, output.text.find('\n', start) - start);
    REQUIRE(line.size() == std::string("state_hash=").size() + 16);
    return line;
}

void check_repeatable(const std::string& ticks) {
    const RunOutput first = run_particles("--ticks " + ticks + " --seed 1");
    const RunOutput second = run_particles("--ticks " + ticks + " --seed 1");
    CHECK(first.text == second.text);
    const std::string hash = hash_line(first);
    CHECK(hash == hash_line(second));
    CHECK(hash != hash_line(run_particles("--ticks " + ticks + " --seed 2")));
    for (const char* threads : {"2", "4", "8", "14"}) {
        INFO("threads " << threads);
        CHECK(hash == hash_line(run_particles("--ticks " + ticks + " --seed 1 --threads " + threads)));
    }
}

}

TEST_CASE("particles prints the same state hash on repeated short runs", "[short]") {
    check_repeatable("120");
}

TEST_CASE("particles prints the same state hash on repeated 600 tick runs", "[long]") {
    check_repeatable("600");
    CHECK(hash_line(run_particles("--ticks 600 --seed 1")) == "state_hash=718df57a35317f9c");
}
