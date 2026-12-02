#include "strata/sim/scene.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace strata::sim {

void ensure_simulation(const SceneDefinition& scene, SceneState& state) {
    if (state.simulation) {
        return;
    }
    SceneConfig config;
    config.seed = state.seed;
    config.threads = state.threads;
    config.entity_count = state.entity_count != 0 ? state.entity_count : scene.default_entity_count;
    config.parameters = state.parameters;
    state.simulation = std::make_unique<SceneSimulation>(config);
    scene.setup(*state.simulation);
    if (state.snapshots.capacity > 0) {
        state.simulation->configure_snapshots(state.snapshots);
    }
}

std::optional<std::size_t> scene_entity_count(const SceneState& state) noexcept {
    if (!state.simulation) {
        return std::nullopt;
    }
    return state.simulation->world().entity_count();
}

std::optional<std::uint64_t> scene_state_hash(const SceneState& state) noexcept {
    if (!state.simulation) {
        return std::nullopt;
    }
    return state.simulation->world().state_hash();
}

WorldExtent scene_extent(const SceneDefinition& scene, const SceneState& state) noexcept {
    if (state.simulation && scene.simulation_extent != nullptr) {
        return scene.simulation_extent(*state.simulation);
    }
    return scene.extent;
}

void collect_scene_draw_list(const SceneDefinition& scene, const SceneState& state, DrawList& out) {
    out.clear();
    if (state.simulation && scene.collect_draw_list != nullptr) {
        scene.collect_draw_list(*state.simulation, out);
    }
}

void collect_scene_draw_list(const SceneDefinition& scene, const SceneState& state, const DrawView& view,
                             DrawList& out) {
    if (scene.collect_view_draw_list == nullptr || !state.simulation) {
        collect_scene_draw_list(scene, state, out);
        return;
    }
    out.clear();
    scene.collect_view_draw_list(*state.simulation, view, out);
}

std::expected<void, std::string> check_scene_parameters(const SceneDefinition& scene,
                                                        std::span<const double> values) {
    if (values.size() > scene.parameters.size()) {
        return std::unexpected(std::format("scene '{}' declares {} parameters, the recording holds {} parameters",
                                           scene.name, scene.parameters.size(), values.size()));
    }
    for (std::size_t index = 0; index < values.size(); ++index) {
        const SceneParameter& declared = scene.parameters[index];
        const double value = values[index];
        if (!std::isfinite(value)) {
            return std::unexpected(std::format("parameter '{}' of scene '{}' is not finite", declared.name, scene.name));
        }
        if (value < declared.min_value || value > declared.max_value) {
            return std::unexpected(std::format("parameter '{}' of scene '{}' is {}, outside the declared range {} to {}",
                                               declared.name, scene.name, value, declared.min_value,
                                               declared.max_value));
        }
        if (declared.kind == ParameterKind::integer && std::floor(value) != value) {
            return std::unexpected(
                std::format("parameter '{}' of scene '{}' is {}, not a whole number", declared.name, scene.name, value));
        }
    }
    return {};
}

namespace {

bool same_field(const ComponentEdit& left, const ComponentEdit& right) noexcept {
    return left.entity == right.entity && left.component == right.component && left.offset == right.offset &&
           left.type == right.type;
}

}

void queue_component_edit(SceneState& state, const ComponentEdit& edit) {
    state.pending_input.tick = state.tick;
    for (ComponentEdit& queued : state.pending_input.edits) {
        if (same_field(queued, edit)) {
            queued.bits = edit.bits;
            return;
        }
    }
    state.pending_input.edits.push_back(edit);
}

std::optional<ComponentEdit> pending_edit_for(const SceneState& state, const ComponentEdit& key) noexcept {
    for (const ComponentEdit& queued : state.pending_input.edits) {
        if (same_field(queued, key)) {
            return queued;
        }
    }
    return std::nullopt;
}

bool pool_matches_threads(const SceneState& state) noexcept {
    if (state.pool == nullptr) {
        return state.threads == 1;
    }
    return state.pool->thread_count() == state.threads;
}

std::vector<double> default_parameter_values(const SceneDefinition& scene) {
    std::vector<double> values;
    values.reserve(scene.parameters.size());
    for (const SceneParameter& parameter : scene.parameters) {
        values.push_back(parameter.default_value);
    }
    return values;
}

}
