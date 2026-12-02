#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "strata/sim/scene_catalog.h"
#include "strata/sim/workload.h"
#include "strata/studio/editor_look.h"
#include "strata/studio/scene_hooks.h"

namespace strata::studio {

struct CaptureOptions {
    const sim::SceneCatalog* catalog = nullptr;
    std::span<const SceneHooks> hooks{};
    std::string panel;
    std::string scene = "blank";
    std::uint64_t tick = 0;
    std::uint64_t seed = 0;
    std::uint32_t entities = 0;
    std::uint32_t shadow_threads = 0;
    std::string out;
    unsigned width = 1600;
    unsigned height = 900;
    std::string play_mode = "off";
    sim::WorkloadFactory workload_factory = nullptr;
    std::vector<std::pair<std::string, double>> parameters;
    EditorLook look = default_editor_look;
};

std::span<const std::string_view> capturable_panels() noexcept;

std::expected<void, std::string> capture_ui(const CaptureOptions& options);

}
