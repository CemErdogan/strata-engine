#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

#include "strata/core/sample_window.h"
#include "strata/sim/scene_catalog.h"
#include "strata/sim/workload.h"
#include "strata/studio/editor_look.h"
#include "strata/studio/scene_hooks.h"

namespace strata::studio {

struct StudioOptions {
    const sim::SceneCatalog* catalog = nullptr;
    std::span<const SceneHooks> hooks{};
    std::string scene = "blank";
    std::uint64_t seed = 0;
    std::uint32_t threads = 1;
    bool force_default_layout = false;
    std::optional<std::uint64_t> exit_after_frames;
    std::uint32_t entities = 0;
    std::uint32_t shadow_threads = 0;
    bool vsync = true;
    unsigned width = 1600;
    unsigned height = 900;
    sim::WorkloadFactory workload_factory = nullptr;
    EditorLook look = default_editor_look;
};

enum class ThrottleKind { none, vsync, limiter };

struct SessionReport {
    bool active = false;
    std::uint64_t frames = 0;
    std::uint64_t rollbacks = 0;
    std::uint64_t resimulated_ticks = 0;
    std::uint64_t max_resimulated = 0;
    std::uint64_t stalls = 0;
    double mean_resimulated = 0.0;
    bool desync = false;
    std::uint64_t hash_first = 0;
    std::uint64_t hash_second = 0;
};

struct StudioReport {
    bool layout_restored = false;
    bool layout_outdated = false;
    ThrottleKind throttle = ThrottleKind::none;
    bool throttle_lost_during_run = false;
    double vsync_interval_ms = 0.0;
    std::string throttle_reason;
    std::string display_description;
    std::uint64_t frames = 0;
    core::SampleSummary frame_ms;
    std::uint64_t warmup_frames = 0;
    std::uint64_t ticks = 0;
    std::uint32_t threads = 1;
    std::size_t entities = 0;
    bool vsync = true;
    core::SampleSummary tick_ms;
    core::SampleSummary sim_ms;
    core::SampleSummary extract_ms;
    core::SampleSummary build_ms;
    core::SampleSummary submit_ms;
    core::SampleSummary ui_ms;
    core::SampleSummary present_ms;
    SessionReport session;
};

std::expected<StudioReport, std::string> run_studio(const StudioOptions& options);

}
