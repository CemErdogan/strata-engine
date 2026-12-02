#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

struct StudioRun {
    int exit_code = -1;
    std::string out;
};

std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

StudioRun run_studio_in(const std::filesystem::path& directory, const std::string& extra_arguments) {
    const std::filesystem::path out_path = directory / "stdout.txt";
    const std::string command = "cd \"" + directory.string() + "\" && \"" + STRATA_EXECUTABLE +
                                "\" studio blank --exit-after-frames 30 " + extra_arguments + " >\"" +
                                out_path.string() + "\" 2>/dev/null";
    const int status = std::system(command.c_str());
    StudioRun run;
    run.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    run.out = read_file(out_path);
    return run;
}

}

TEST_CASE("the studio layout is built once and restored on the next start") {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_studio_layout_" + std::to_string(::getpid()));
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);

    const StudioRun first = run_studio_in(directory, "");
    REQUIRE(first.exit_code == 0);
    CHECK_THAT(first.out, Catch::Matchers::StartsWith("layout=default "));
    CHECK(std::filesystem::exists(directory / "imgui.ini"));

    const StudioRun second = run_studio_in(directory, "");
    REQUIRE(second.exit_code == 0);
    CHECK_THAT(second.out, Catch::Matchers::StartsWith("layout=restored "));

    const StudioRun forced = run_studio_in(directory, "--layout default");
    REQUIRE(forced.exit_code == 0);
    CHECK_THAT(forced.out, Catch::Matchers::StartsWith("layout=default "));

    std::filesystem::remove_all(directory);
}

TEST_CASE("a layout saved for another panel set is replaced by the default layout exactly once") {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_studio_layout_old_" + std::to_string(::getpid()));
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);

    REQUIRE(run_studio_in(directory, "").exit_code == 0);
    const std::filesystem::path ini = directory / "imgui.ini";
    const std::string saved = read_file(ini);
    const std::size_t section = saved.find("[StrataLayout][Main]");
    REQUIRE(section != std::string::npos);

    SECTION("an ini written before layouts carried a version") {
        std::ofstream(ini, std::ios::trunc) << saved.substr(0, section);
    }
    SECTION("an ini whose version belongs to another panel set") {
        const std::size_t value = saved.find("Signature=", section);
        REQUIRE(value != std::string::npos);
        std::string altered = saved;
        altered.replace(value, std::string("Signature=0000000000000000").size(), "Signature=0000000000000001");
        std::ofstream(ini, std::ios::trunc) << altered;
    }

    const StudioRun replaced = run_studio_in(directory, "");
    REQUIRE(replaced.exit_code == 0);
    CHECK_THAT(replaced.out, Catch::Matchers::StartsWith("layout=default "));
    CHECK_THAT(replaced.out, Catch::Matchers::ContainsSubstring("layout_note="));

    const StudioRun again = run_studio_in(directory, "");
    REQUIRE(again.exit_code == 0);
    CHECK_THAT(again.out, Catch::Matchers::StartsWith("layout=restored "));
    CHECK_THAT(again.out, !Catch::Matchers::ContainsSubstring("layout_note="));

    std::filesystem::remove_all(directory);
}

TEST_CASE("the studio exit report names the throttle source") {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_studio_throttle_" + std::to_string(::getpid()));
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);

    const StudioRun vsync = run_studio_in(directory, "");
    REQUIRE(vsync.exit_code == 0);
    CHECK_THAT(vsync.out, Catch::Matchers::ContainsSubstring("throttle="));
    CHECK_THAT(vsync.out, Catch::Matchers::ContainsSubstring("vsync_interval_ms="));
    CHECK_THAT(vsync.out, Catch::Matchers::ContainsSubstring("display=\""));

    const StudioRun unthrottled = run_studio_in(directory, "--no-vsync");
    REQUIRE(unthrottled.exit_code == 0);
    CHECK_THAT(unthrottled.out, Catch::Matchers::ContainsSubstring("throttle=none"));

    std::filesystem::remove_all(directory);
}
