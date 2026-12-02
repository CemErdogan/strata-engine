#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "strata/sim/color8.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/player_input.h"
#include "strata/sim/scene_simulation.h"

namespace strata::sim {

enum class ParameterKind : std::uint8_t { real, integer };

struct SceneParameter {
    std::string_view name;
    ParameterKind kind = ParameterKind::real;
    double default_value = 0.0;
    double min_value = 0.0;
    double max_value = 1.0;
};

struct WorldExtent {
    float width = 1280.0F;
    float height = 720.0F;
};

struct SceneState {
    std::uint64_t seed = 0;
    std::uint32_t threads = 1;
    jobs::ThreadPool* pool = nullptr;
    std::uint32_t entity_count = 0;
    std::vector<double> parameters;
    std::uint64_t tick = 0;
    InputFrame pending_input;
    SnapshotSettings snapshots;
    std::unique_ptr<SceneSimulation> simulation;
};

struct SceneDefinition {
    std::string_view name;
    Color8 background;
    std::uint32_t default_entity_count;
    void (*setup)(SceneSimulation& simulation);
    WorldExtent extent{};
    std::span<const SceneParameter> parameters{};
    void (*collect_draw_list)(const SceneSimulation& simulation, DrawList& out) = nullptr;
    WorldExtent (*simulation_extent)(const SceneSimulation& simulation) = nullptr;
    const PlayerInputBinding* player_inputs = nullptr;
    void (*scripted_input)(const SceneSimulation& simulation, std::uint64_t tick,
                           std::vector<ComponentEdit>& edits) = nullptr;
    void (*describe)(const SceneSimulation& simulation, std::string& out) = nullptr;
    void (*collect_view_draw_list)(const SceneSimulation& simulation, const DrawView& view, DrawList& out) = nullptr;
    bool (*waits_for_input)(const SceneSimulation& simulation) = nullptr;
};

void ensure_simulation(const SceneDefinition& scene, SceneState& state);
std::optional<std::size_t> scene_entity_count(const SceneState& state) noexcept;
std::optional<std::uint64_t> scene_state_hash(const SceneState& state) noexcept;
WorldExtent scene_extent(const SceneDefinition& scene, const SceneState& state) noexcept;
void collect_scene_draw_list(const SceneDefinition& scene, const SceneState& state, DrawList& out);
void collect_scene_draw_list(const SceneDefinition& scene, const SceneState& state, const DrawView& view,
                             DrawList& out);
void queue_component_edit(SceneState& state, const ComponentEdit& edit);
std::optional<ComponentEdit> pending_edit_for(const SceneState& state, const ComponentEdit& key) noexcept;
std::vector<double> default_parameter_values(const SceneDefinition& scene);
std::expected<void, std::string> check_scene_parameters(const SceneDefinition& scene,
                                                        std::span<const double> values);
bool pool_matches_threads(const SceneState& state) noexcept;

}
