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

std::filesystem::path scratch_directory(const std::string& name) {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / ("strata_" + name + "_" + std::to_string(::getpid()));
    std::filesystem::create_directories(directory);
    return directory;
}

const std::string blank_arguments = " --scene blank --tick 1 --seed 1";
const std::string swarm_arguments = " --scene swarm --tick 120 --seed 1 --entities 2000";
const std::string rubble_arguments = " --scene rubble --tick 120 --seed 1";
const std::string arena_arguments = " --scene arena --tick 240 --seed 1";
const std::string garden_arguments = " --scene swarm-garden --tick 120 --seed 1 --entities 4000 --shadow-threads 4";
const std::string towers_viewport_arguments = " --scene rubble-towers --tick 240 --seed 1";
const std::string towers_history_arguments = " --scene rubble-towers --tick 300 --seed 1";
const std::string echo_arguments = " --scene echo-arena --tick 240 --seed 1";
const std::string block_viewport_arguments = " --scene last-block --tick 3300 --seed 1";
const std::string block_history_arguments = " --scene last-block --tick 900 --seed 1";
const std::string block_shortcuts_arguments = " --scene last-block --tick 1 --seed 1";
const std::string block_build_arguments = " --scene last-block --tick 30 --seed 1 --parameter autoplay=0";
const std::string particles_arguments = " --scene particles --tick 120 --seed 1 --entities 2000";

int capture_panel(const std::string& panel, const std::filesystem::path& out,
                  const std::string& arguments = blank_arguments) {
    const std::string command = std::string("\"") + STRATA_EXECUTABLE + "\" capture-ui " + panel + arguments +
                                " --out \"" + out.string() + "\" >/dev/null 2>&1";
    const int status = std::system(command.c_str());
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool update_requested() {
    const char* value = std::getenv("STRATA_UPDATE_REFERENCES");
    return value != nullptr && std::string(value) == "1";
}

void check_panel_against_reference(const std::string& panel, const std::string& arguments = blank_arguments,
                                   const std::string& reference_name = "") {
    const std::string name = reference_name.empty() ? panel : reference_name;
    const std::filesystem::path directory = scratch_directory("ui_" + name);
    const std::filesystem::path captured = directory / (name + ".png");
    REQUIRE(capture_panel(panel, captured, arguments) == 0);
    const std::filesystem::path reference = std::filesystem::path(STRATA_REFERENCE_DIR) / (name + ".png");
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

}

TEST_CASE("the viewport panel capture matches its reference") {
    check_panel_against_reference("viewport");
}

TEST_CASE("the console panel capture matches its reference") {
    check_panel_against_reference("console");
}

TEST_CASE("the statistics panel capture matches its reference") {
    check_panel_against_reference("statistics");
}

TEST_CASE("the viewport panel capture of the particles scene matches its reference") {
    check_panel_against_reference("viewport", particles_arguments, "viewport_particles");
}

TEST_CASE("the scene launcher panel capture matches its reference") {
    check_panel_against_reference("scene-launcher", particles_arguments);
}

TEST_CASE("the entity inspector panel capture matches its reference") {
    check_panel_against_reference("entity-inspector", particles_arguments);
}

TEST_CASE("the archetype browser panel capture matches its reference") {
    check_panel_against_reference("archetype-browser", particles_arguments);
}

TEST_CASE("the benchmark runner panel capture matches its reference") {
    check_panel_against_reference("benchmark-runner", particles_arguments);
}

TEST_CASE("the schedule graph panel capture matches its reference") {
    check_panel_against_reference("schedule-graph", particles_arguments);
}

TEST_CASE("the job timeline panel capture matches its reference") {
    check_panel_against_reference("job-timeline", particles_arguments);
}

TEST_CASE("the replay scrubber panel capture matches its reference") {
    check_panel_against_reference("replay-scrubber", swarm_arguments);
}

TEST_CASE("the determinism monitor panel capture matches its reference", "[cross_thread]") {
    check_panel_against_reference("determinism-monitor", swarm_arguments);
}

TEST_CASE("the snapshot inspector panel capture matches its reference") {
    check_panel_against_reference("snapshot-inspector", swarm_arguments);
}

TEST_CASE("the physics debug panel capture matches its reference", "[cross_thread]") {
    check_panel_against_reference("physics-debug", rubble_arguments);
}

TEST_CASE("the network simulator panel capture matches its reference") {
    check_panel_against_reference("network-simulator", arena_arguments);
}

TEST_CASE("the shortcuts window capture matches its reference") {
    check_panel_against_reference("shortcuts");
}

TEST_CASE("the play mode capture shows only the viewport and matches its reference") {
    check_panel_against_reference("viewport", particles_arguments + " --play-mode on", "viewport_play_mode");
}

TEST_CASE("leaving play mode restores the previous layout unchanged") {
    const std::filesystem::path directory = scratch_directory("ui_play_roundtrip");
    struct Case {
        std::string panel;
        std::string arguments;
    };
    for (const Case& item : {Case{"viewport", particles_arguments}, Case{"scene-launcher", particles_arguments},
                             Case{"replay-scrubber", swarm_arguments}, Case{"statistics", blank_arguments}}) {
        const std::filesystem::path plain = directory / (item.panel + "_plain.png");
        const std::filesystem::path round = directory / (item.panel + "_roundtrip.png");
        REQUIRE(capture_panel(item.panel, plain, item.arguments) == 0);
        REQUIRE(capture_panel(item.panel, round, item.arguments + " --play-mode roundtrip") == 0);
        INFO(item.panel);
        CHECK(strata::tests::files_are_byte_identical(plain, round));
    }
}

TEST_CASE("two captures of the same panel are byte identical") {
    const std::filesystem::path directory = scratch_directory("ui_repeat");
    REQUIRE(capture_panel("statistics", directory / "first.png") == 0);
    REQUIRE(capture_panel("statistics", directory / "second.png") == 0);
    CHECK(strata::tests::files_are_byte_identical(directory / "first.png", directory / "second.png"));
}

TEST_CASE("two captures of the determinism monitor panel are byte identical", "[cross_thread]") {
    const std::filesystem::path directory = scratch_directory("ui_monitor_repeat");
    REQUIRE(capture_panel("determinism-monitor", directory / "monitor_first.png", swarm_arguments) == 0);
    REQUIRE(capture_panel("determinism-monitor", directory / "monitor_second.png", swarm_arguments) == 0);
    CHECK(strata::tests::files_are_byte_identical(directory / "monitor_first.png", directory / "monitor_second.png"));
}

TEST_CASE("the image comparison reports differences beyond the tolerance") {
    strata::tests::DecodedImage left;
    left.width = 2;
    left.height = 1;
    left.rgba = {10, 10, 10, 255, 20, 20, 20, 255};
    strata::tests::DecodedImage right = left;
    right.rgba[4] = 30;
    const auto loose = strata::tests::compare_images(left, right, 15);
    const auto tight = strata::tests::compare_images(left, right, 5);
    CHECK(loose.differing_pixels == 0);
    CHECK(tight.differing_pixels == 1);
    CHECK(tight.largest_channel_difference == 10);
    CHECK(tight.differing_fraction() == 0.5);
    right.width = 1;
    CHECK_FALSE(strata::tests::compare_images(left, right, 5).comparable);
}

TEST_CASE("the viewport panel capture of the swarm garden HUD matches its reference") {
    check_panel_against_reference("viewport", garden_arguments, "viewport_swarm-garden");
}

TEST_CASE("the viewport panel capture of the rubble towers HUD matches its reference", "[cross_thread]") {
    check_panel_against_reference("viewport", towers_viewport_arguments, "viewport_rubble-towers");
}

TEST_CASE("the replay scrubber capture of the rubble towers shows a populated history", "[cross_thread]") {
    check_panel_against_reference("replay-scrubber", towers_history_arguments, "replay-scrubber_rubble-towers");
}

TEST_CASE("the viewport panel capture of the echo arena shows two peer views, the HUD and a rollback marker") {
    check_panel_against_reference("viewport", echo_arguments, "viewport_echo-arena");
}

TEST_CASE("the network simulator panel capture of the echo arena matches its reference") {
    check_panel_against_reference("network-simulator", echo_arguments, "network-simulator_echo-arena");
}

namespace {

std::size_t count_rollback_alert_pixels(const std::filesystem::path& captured) {
    strata::tests::DecodedImage image;
    if (!strata::tests::decode_png_file(captured, image)) {
        return 0;
    }
    std::size_t marker_pixels = 0;
    for (std::size_t offset = 0; offset + 3 < image.rgba.size(); offset += 4) {
        const int red = image.rgba[offset];
        const int green = image.rgba[offset + 1];
        const int blue = image.rgba[offset + 2];
        if (red > 200 && green > 55 && green < 115 && blue > 120 && blue < 185) {
            ++marker_pixels;
        }
    }
    return marker_pixels;
}

}

TEST_CASE("the echo arena viewport capture shows the plain alert-coloured rollback note and outline") {
    const std::filesystem::path directory = scratch_directory("ui_echo_marker");
    const std::filesystem::path at_note = directory / "echo_note.png";
    REQUIRE(capture_panel("viewport", at_note, echo_arguments) == 0);
    CHECK(count_rollback_alert_pixels(at_note) > 400);
    const std::filesystem::path at_outline = directory / "echo_outline.png";
    REQUIRE(capture_panel("viewport", at_outline, " --scene echo-arena --tick 250 --seed 1") == 0);
    CHECK(count_rollback_alert_pixels(at_outline) > 520);
}

TEST_CASE("the viewport capture of the last block shows the game HUD and the benchmark strip") {
    check_panel_against_reference("viewport", block_viewport_arguments, "viewport_last-block");
}

TEST_CASE("the viewport capture of a manual last block game shows the bar that places walls and units") {
    check_panel_against_reference("viewport", block_build_arguments, "viewport_last-block_build");
}

TEST_CASE("the replay scrubber capture of the last block shows a rewound history") {
    check_panel_against_reference("replay-scrubber", block_history_arguments, "replay-scrubber_last-block");
}

TEST_CASE("the shortcuts capture of the last block lists the bindings of the scene") {
    check_panel_against_reference("shortcuts", block_shortcuts_arguments, "shortcuts_last-block");
}
