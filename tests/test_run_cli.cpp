#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stb_image.h>

#include <nlohmann/json.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "strata/core/build_info.h"
#include "strata/core/info_json.h"
#include "strata/core/merge_order.h"
#include "strata/sim/recording.h"
#include "scene_catalog_fixture.h"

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
        std::filesystem::temp_directory_path() / ("strata_test_run_cli_" + std::to_string(::getpid()));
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

struct DecodedPng {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;
};

DecodedPng decode_png(const std::filesystem::path& path) {
    DecodedPng decoded;
    int channels = 0;
    unsigned char* data = stbi_load(path.string().c_str(), &decoded.width, &decoded.height, &channels, 4);
    REQUIRE(data != nullptr);
    decoded.pixels.assign(data, data + static_cast<std::size_t>(decoded.width) * static_cast<std::size_t>(decoded.height) * 4);
    stbi_image_free(data);
    return decoded;
}

void check_all_pixels_equal_clear_colour(const DecodedPng& image) {
    const auto* blank = strata::tests::builtin_catalog().find("blank");
    REQUIRE(blank != nullptr);
    std::size_t mismatches = 0;
    for (std::size_t offset = 0; offset < image.pixels.size(); offset += 4) {
        if (image.pixels[offset] != blank->background.r || image.pixels[offset + 1] != blank->background.g ||
            image.pixels[offset + 2] != blank->background.b || image.pixels[offset + 3] != blank->background.a) {
            ++mismatches;
        }
    }
    CHECK(mismatches == 0);
}

}

TEST_CASE("info prints one JSON object with the required keys") {
    const CommandResult result = run_strata("info");
    REQUIRE(result.exit_code == 0);
    const nlohmann::json info = nlohmann::json::parse(result.out, nullptr, false);
    REQUIRE_FALSE(info.is_discarded());
    REQUIRE(info.is_object());
    for (const char* key : {"model", "arch", "os_version", "memory_bytes"}) {
        CHECK(info["machine"].contains(key));
    }
    CHECK(info["machine"]["memory_bytes"].get<std::uint64_t>() > 0);
    for (const char* key : {"hw.perflevel0.physicalcpu", "hw.perflevel1.physicalcpu", "logical"}) {
        CHECK(info["cores"].contains(key));
    }
    CHECK(info["cores"]["logical"].get<unsigned>() >= info["cores"]["hw.perflevel0.physicalcpu"].get<unsigned>());
    CHECK_FALSE(info["compiler"]["id"].get<std::string>().empty());
    CHECK_FALSE(info["compiler"]["version"].get<std::string>().empty());
    CHECK_FALSE(info["build"]["type"].get<std::string>().empty());
    CHECK_THAT(info["build"]["compile_flags"].get<std::string>(),
               Catch::Matchers::ContainsSubstring("-ffp-contract=off"));
    REQUIRE(info["dependencies"].is_array());
    CHECK(info["dependencies"].size() == strata::core::dependency_pins().size());
    bool found_sfml = false;
    for (const auto& dependency : info["dependencies"]) {
        CHECK_FALSE(dependency["tag"].get<std::string>().empty());
        CHECK(dependency["commit"].get<std::string>().size() == 40);
        found_sfml = found_sfml || dependency["name"] == "sfml";
    }
    CHECK(found_sfml);
    CHECK(info["git"]["commit"].is_string());
    CHECK(info["git"]["dirty"].is_boolean());
}

TEST_CASE("the library info block matches the command output") {
    const CommandResult result = run_strata("info");
    REQUIRE(result.exit_code == 0);
    CHECK(nlohmann::json::parse(strata::core::info_json()) == nlohmann::json::parse(result.out));
}

TEST_CASE("run blank dumps a PNG of the default size filled with the clear colour") {
    const std::filesystem::path frame = scratch_directory() / "default.png";
    const CommandResult result = run_strata("run blank --headless --ticks 1 --dump-frame \"" + frame.string() + "\"");
    REQUIRE(result.exit_code == 0);
    const DecodedPng image = decode_png(frame);
    CHECK(image.width == 1280);
    CHECK(image.height == 720);
    check_all_pixels_equal_clear_colour(image);
}

TEST_CASE("run blank honours a configured frame size") {
    const std::filesystem::path frame = scratch_directory() / "small.png";
    const CommandResult result = run_strata("run blank --headless --width 200 --height 90 --seed 5 --threads 3 --dump-frame \"" + frame.string() + "\"");
    REQUIRE(result.exit_code == 0);
    const DecodedPng image = decode_png(frame);
    CHECK(image.width == 200);
    CHECK(image.height == 90);
    check_all_pixels_equal_clear_colour(image);
}

TEST_CASE("run reports the ticks it advanced") {
    const CommandResult result = run_strata("run blank --headless --ticks 7 --seed 9 --threads 2");
    REQUIRE(result.exit_code == 0);
    CHECK_THAT(result.out, Catch::Matchers::ContainsSubstring("ticks=7"));
}

TEST_CASE("argument errors return a non-zero code and a one-line message") {
    const char* const usage_errors[] = {
        "run nosuchscene --headless",
        "run",
        "run blank --headless --ticks abc",
        "run blank --headless --ticks -1",
        "run blank --headless --threads 0",
        "run blank --headless --threads 257",
        "studio blank --threads 257",
        "studio blank --threads 0",
        "run blank --headless --entities 0",
        "run blank --headless --ticks",
        "run blank --headless --bogus",
        "run blank extra --headless",
        "run blank --headless --width 0",
        "info extra",
    };
    for (const char* arguments : usage_errors) {
        INFO(arguments);
        const CommandResult result = run_strata(arguments);
        CHECK(result.exit_code == 2);
        CHECK(std::count(result.err.begin(), result.err.end(), '\n') == 1);
        CHECK(result.out.empty());
    }
}

TEST_CASE("run records a scene and replays the recording through the command line") {
    const std::filesystem::path recording = scratch_directory() / "swarm.rec";
    const CommandResult recorded = run_strata("run swarm --headless --ticks 12 --seed 3 --entities 800 --threads 1 "
                                              "--print-hash --record \"" + recording.string() + "\"");
    REQUIRE(recorded.exit_code == 0);
    CHECK_THAT(recorded.out, Catch::Matchers::ContainsSubstring("recorded="));
    const std::size_t hash_start = recorded.out.find("state_hash=");
    REQUIRE(hash_start != std::string::npos);
    const std::string hash = recorded.out.substr(hash_start, 11 + 16);

    const CommandResult replayed = run_strata("run --replay \"" + recording.string() + "\" --threads 1 --print-hash");
    CHECK(replayed.exit_code == 0);
    CHECK_THAT(replayed.out, Catch::Matchers::ContainsSubstring("scene=swarm seed=3 entities=800 ticks=12"));
    CHECK_THAT(replayed.out, Catch::Matchers::ContainsSubstring("result=identical"));
    CHECK_THAT(replayed.out, Catch::Matchers::ContainsSubstring(hash));
}

TEST_CASE("replay rejects conflicting options and unreadable recordings") {
    const char* const usage_errors[] = {
        "run swarm --replay x.rec",
        "run --replay x.rec --ticks 5",
        "run --replay x.rec --seed 5",
        "run --replay x.rec --entities 5",
        "run --replay x.rec --record y.rec",
    };
    for (const char* arguments : usage_errors) {
        INFO(arguments);
        const CommandResult result = run_strata(arguments);
        CHECK(result.exit_code == 2);
        CHECK(std::count(result.err.begin(), result.err.end(), '\n') == 1);
    }
    const std::filesystem::path garbage = scratch_directory() / "garbage.rec";
    std::ofstream(garbage) << "not a recording";
    const CommandResult result = run_strata("run --replay \"" + garbage.string() + "\"");
    CHECK(result.exit_code == 1);
    CHECK_THAT(result.err, Catch::Matchers::ContainsSubstring("bad magic"));
    CHECK(run_strata("run --replay /nonexistent_dir_strata/missing.rec").exit_code == 1);
}

TEST_CASE("replay refuses a recording of another build variant and warns about another commit") {
    const std::filesystem::path recording_path = scratch_directory() / "variant.rec";
    REQUIRE(run_strata("run rubble --headless --ticks 5 --entities 400 --threads 1 --record \"" +
                       recording_path.string() + "\"")
                .exit_code == 0);
    const auto recorded = strata::sim::load_recording(recording_path.string());
    REQUIRE(recorded.has_value());
    REQUIRE(recorded->identity.has_value());

    strata::sim::Recording other_contact = *recorded;
    other_contact.identity->contact_order = recorded->identity->contact_order == strata::core::ContactOrder::cell
                                                ? strata::core::ContactOrder::pair
                                                : strata::core::ContactOrder::cell;
    const std::filesystem::path forged_path = scratch_directory() / "other_contact.rec";
    REQUIRE(strata::sim::save_recording(forged_path.string(), other_contact).has_value());
    const CommandResult refused = run_strata("run --replay \"" + forged_path.string() + "\"");
    CHECK(refused.exit_code == 1);
    CHECK(refused.out.empty());
    CHECK_THAT(refused.err, Catch::Matchers::ContainsSubstring("contact order 'cell'"));
    CHECK_THAT(refused.err, Catch::Matchers::ContainsSubstring("contact order 'pair'"));

    strata::sim::Recording other_commit = *recorded;
    other_commit.identity->git_commit = "1111111111111111111111111111111111111111";
    const std::filesystem::path commit_path = scratch_directory() / "other_commit.rec";
    REQUIRE(strata::sim::save_recording(commit_path.string(), other_commit).has_value());
    const CommandResult warned = run_strata("run --replay \"" + commit_path.string() + "\"");
    CHECK(warned.exit_code == 0);
    CHECK_THAT(warned.out, Catch::Matchers::ContainsSubstring("result=identical"));
    CHECK_THAT(warned.err, Catch::Matchers::ContainsSubstring("warning"));
    CHECK_THAT(warned.err, Catch::Matchers::ContainsSubstring("1111111111111111111111111111111111111111"));
}

TEST_CASE("replay refuses a forged recording with a parameter outside the scene table") {
    const std::filesystem::path recording_path = scratch_directory() / "parameters.rec";
    REQUIRE(run_strata("run swarm --headless --ticks 3 --entities 200 --threads 1 --record \"" +
                       recording_path.string() + "\"")
                .exit_code == 0);
    auto forged = strata::sim::load_recording(recording_path.string());
    REQUIRE(forged.has_value());
    forged->parameters = {0.08, 0.6, 20.0, 1.0e9};
    REQUIRE(strata::sim::save_recording(recording_path.string(), *forged).has_value());
    const CommandResult refused = run_strata("run --replay \"" + recording_path.string() + "\"");
    CHECK(refused.exit_code == 1);
    CHECK(refused.out.empty());
    CHECK_THAT(refused.err, Catch::Matchers::ContainsSubstring("'separation_radius'"));
}

TEST_CASE("the reported build information names the merge order") {
    const CommandResult result = run_strata("info");
    REQUIRE(result.exit_code == 0);
    const nlohmann::json info = nlohmann::json::parse(result.out);
    REQUIRE(info["build"].contains("ordered_merge"));
    CHECK(info["build"]["ordered_merge"].get<bool>() == strata::core::build_info().ordered_merge);
    REQUIRE(info["build"].contains("contact_order"));
    CHECK(info["build"]["contact_order"].get<std::string>() == std::string(strata::core::build_info().contact_order));
}

TEST_CASE("an unwritable frame path fails cleanly") {
    const CommandResult result = run_strata("run blank --headless --dump-frame /nonexistent_dir_strata/frame.png");
    CHECK(result.exit_code == 1);
    CHECK(std::count(result.err.begin(), result.err.end(), '\n') == 1);
}
