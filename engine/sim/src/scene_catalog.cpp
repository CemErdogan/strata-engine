#include "strata/sim/scene_catalog.h"

namespace strata::sim {

SceneCatalog::SceneCatalog(std::span<const SceneDefinition> scenes) {
    append(scenes);
}

void SceneCatalog::append(std::span<const SceneDefinition> scenes) {
    scenes_.insert(scenes_.end(), scenes.begin(), scenes.end());
}

const SceneDefinition* SceneCatalog::find(std::string_view name) const noexcept {
    for (const SceneDefinition& scene : scenes_) {
        if (scene.name == name) {
            return &scene;
        }
    }
    return nullptr;
}

std::optional<std::size_t> SceneCatalog::index_of(std::string_view name) const noexcept {
    for (std::size_t index = 0; index < scenes_.size(); ++index) {
        if (scenes_[index].name == name) {
            return index;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> SceneCatalog::index_of(const SceneDefinition* scene) const noexcept {
    for (std::size_t index = 0; index < scenes_.size(); ++index) {
        if (&scenes_[index] == scene) {
            return index;
        }
    }
    return std::nullopt;
}

}
