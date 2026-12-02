#pragma once

#include <span>
#include <string_view>

#include "strata/sim/scene_catalog.h"
#include "strata/sim/scene_run.h"

namespace strata::app {

sim::SceneCatalog make_scene_catalog();

int run_info_command(std::span<const std::string_view> arguments);
int run_run_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog);
int run_bench_command(std::span<const std::string_view> arguments);
int run_snapshot_bench_command(std::span<const std::string_view> arguments);
int run_studio_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog);
int run_capture_ui_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog);
int run_rollback_test_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog);
int run_verify_determinism_command(std::span<const std::string_view> arguments, const sim::SceneCatalog& catalog,
                                   const sim::TickPerturbation& perturbation = {});

}
