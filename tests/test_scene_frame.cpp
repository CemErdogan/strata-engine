#include <catch2/catch_test_macros.hpp>

#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#include "png_compare.h"

namespace {

constexpr int per_channel_tolerance = 6;
constexpr double allowed_differing_fraction = 0.002;

std::filesystem::path scratch_directory() {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_scene_frame_" + std::to_string(::getpid()));
    std::filesystem::create_directories(directory);
    return directory;
}

struct FrameCase {
    const char* scene;
    const char* arguments;
};

constexpr FrameCase particles_case{"particles", "--ticks 120 --seed 1"};
constexpr FrameCase swarm_case{"swarm", "--ticks 120 --seed 1 --entities 4000"};
constexpr FrameCase rubble_case{"rubble", "--ticks 240 --seed 1"};
constexpr FrameCase arena_case{"arena", "--ticks 240 --seed 1"};
constexpr FrameCase towers_case{"rubble-towers", "--ticks 240 --seed 1"};
constexpr FrameCase echo_case{"echo-arena", "--ticks 300 --seed 1"};
constexpr FrameCase block_case{"last-block", "--ticks 3300 --seed 1"};
constexpr FrameCase garden_case{"swarm-garden", "--ticks 300 --seed 1 --entities 4000"};

int dump_frame(const FrameCase& frame, const std::filesystem::path& out) {
    const std::string command = std::string("\"") + STRATA_EXECUTABLE + "\" run " + frame.scene +
                                " --headless " + frame.arguments + " --dump-frame \"" + out.string() +
                                "\" >/dev/null 2>&1";
    const int status = std::system(command.c_str());
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool update_requested() {
    const char* value = std::getenv("STRATA_UPDATE_REFERENCES");
    return value != nullptr && std::string(value) == "1";
}

void check_against_reference(const FrameCase& frame) {
    const std::filesystem::path captured = scratch_directory() / (std::string(frame.scene) + ".png");
    REQUIRE(dump_frame(frame, captured) == 0);
    const std::filesystem::path reference =
        std::filesystem::path(STRATA_FRAME_REFERENCE_DIR) / (std::string(frame.scene) + ".png");
    if (update_requested()) {
        std::filesystem::create_directories(reference.parent_path());
        std::filesystem::copy_file(captured, reference, std::filesystem::copy_options::overwrite_existing);
    }
    REQUIRE(std::filesystem::exists(reference));
    const strata::tests::ImageDifference difference =
        strata::tests::compare_png_files(captured, reference, per_channel_tolerance);
    REQUIRE(difference.comparable);
    INFO("largest channel difference " << difference.largest_channel_difference);
    INFO("differing pixels " << difference.differing_pixels << " of " << difference.total_pixels);
    CHECK(difference.differing_fraction() <= allowed_differing_fraction);
}

std::size_t lit_pixels_of(const std::filesystem::path& path) {
    strata::tests::DecodedImage image;
    REQUIRE(strata::tests::decode_png_file(path, image));
    std::size_t lit = 0;
    for (std::size_t offset = 0; offset < image.rgba.size(); offset += 4) {
        const int brightness = image.rgba[offset] + image.rgba[offset + 1] + image.rgba[offset + 2];
        lit += brightness > 200 ? 1U : 0U;
    }
    return lit;
}

void check_repeatable_and_lit(const FrameCase& frame, std::size_t minimum_lit_pixels) {
    const std::filesystem::path directory = scratch_directory();
    const std::string name = frame.scene;
    REQUIRE(dump_frame(frame, directory / (name + "_first.png")) == 0);
    REQUIRE(dump_frame(frame, directory / (name + "_second.png")) == 0);
    CHECK(strata::tests::files_are_byte_identical(directory / (name + "_first.png"),
                                                  directory / (name + "_second.png")));
    CHECK(lit_pixels_of(directory / (name + "_first.png")) > minimum_lit_pixels);
}

}

TEST_CASE("the particles frame at tick 120 and seed 1 matches its reference") {
    check_against_reference(particles_case);
}

TEST_CASE("the particles frame shows particles and is repeatable") {
    check_repeatable_and_lit(particles_case, 2000);
}

TEST_CASE("the swarm frame at tick 120 and seed 1 matches its reference") {
    check_against_reference(swarm_case);
}

TEST_CASE("the swarm frame shows boids and is repeatable") {
    check_repeatable_and_lit(swarm_case, 1000);
}

TEST_CASE("the rubble frame at tick 240 and seed 1 matches its reference", "[cross_thread]") {
    check_against_reference(rubble_case);
}

TEST_CASE("the rubble frame shows bodies and is repeatable", "[cross_thread]") {
    check_repeatable_and_lit(rubble_case, 2000);
}

TEST_CASE("the arena frame at tick 240 and seed 1 matches its reference") {
    check_against_reference(arena_case);
}

TEST_CASE("the arena frame shows the avatars under autopilot and is repeatable") {
    check_repeatable_and_lit(arena_case, 3000);
}

TEST_CASE("the swarm garden frame at tick 300 and seed 1 matches its reference") {
    check_against_reference(garden_case);
}

TEST_CASE("the swarm garden frame shows the species and the scripted pointer and is repeatable") {
    check_repeatable_and_lit(garden_case, 1500);
}

TEST_CASE("the rubble towers frame at tick 240 and seed 1 matches its reference", "[cross_thread]") {
    check_against_reference(towers_case);
}

TEST_CASE("the rubble towers frame shows towers and projectiles and is repeatable", "[cross_thread]") {
    check_repeatable_and_lit(towers_case, 20000);
}

TEST_CASE("the echo arena frame at tick 300 and seed 1 matches its reference") {
    check_against_reference(echo_case);
}

TEST_CASE("the echo arena frame shows both duellists and the pillars and is repeatable") {
    check_repeatable_and_lit(echo_case, 8000);
}

TEST_CASE("the last block frame at tick 3300 and seed 1 matches its reference") {
    check_against_reference(block_case);
}

TEST_CASE("the last block frame shows the city, the defenders and the walkers and is repeatable") {
    check_repeatable_and_lit(block_case, 300);
}
