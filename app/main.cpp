#include <array>
#include <cstdio>
#include <span>
#include <string_view>
#include <vector>

#include "commands.h"
#include "exit_codes.h"
#include "strata/sim/scene_catalog.h"

namespace {

constexpr std::array<std::string_view, 8> known_commands = {
    "studio", "run", "capture-ui", "bench", "verify-determinism", "snapshot-bench",
    "rollback-test", "info"};

void print_usage(std::FILE* out) {
    std::fputs("usage: strata <command> [options]\n\ncommands:\n", out);
    for (std::string_view command : known_commands) {
        std::fprintf(out, "  %.*s\n", static_cast<int>(command.size()), command.data());
    }
}

bool is_known_command(std::string_view name) {
    for (std::string_view command : known_commands) {
        if (command == name) {
            return true;
        }
    }
    return false;
}

bool is_help_request(std::string_view name) {
    return name == "help" || name == "--help" || name == "-h";
}

}

int main(int argc, char** argv) {
    using namespace strata::app;
    if (argc < 2 || is_help_request(argv[1])) {
        print_usage(stdout);
        return exit_ok;
    }
    const std::string_view command = argv[1];
    std::vector<std::string_view> rest;
    for (int index = 2; index < argc; ++index) {
        rest.emplace_back(argv[index]);
    }
    if (command == "info") {
        return run_info_command(rest);
    }
    const strata::sim::SceneCatalog catalog = make_scene_catalog();
    if (command == "run") {
        return run_run_command(rest, catalog);
    }
    if (command == "bench") {
        return run_bench_command(rest);
    }
    if (command == "snapshot-bench") {
        return run_snapshot_bench_command(rest);
    }
    if (command == "studio") {
        return run_studio_command(rest, catalog);
    }
    if (command == "capture-ui") {
        return run_capture_ui_command(rest, catalog);
    }
    if (command == "rollback-test") {
        return run_rollback_test_command(rest, catalog);
    }
    if (command == "verify-determinism") {
        return run_verify_determinism_command(rest, catalog);
    }
    if (is_known_command(command)) {
        std::fprintf(stderr, "strata: command '%s' is not implemented yet\n", argv[1]);
        return exit_not_implemented;
    }
    std::fprintf(stderr, "strata: unknown command '%s'\n\n", argv[1]);
    print_usage(stderr);
    return exit_usage;
}
