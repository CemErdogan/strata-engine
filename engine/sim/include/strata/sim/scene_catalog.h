#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "strata/sim/scene.h"

namespace strata::sim {

class SceneCatalog {
public:
    SceneCatalog() = default;
    explicit SceneCatalog(std::span<const SceneDefinition> scenes);
    SceneCatalog(const SceneCatalog&) = delete;
    SceneCatalog& operator=(const SceneCatalog&) = delete;
    SceneCatalog(SceneCatalog&&) noexcept = default;
    SceneCatalog& operator=(SceneCatalog&&) noexcept = default;

    void append(std::span<const SceneDefinition> scenes);

    std::span<const SceneDefinition> scenes() const noexcept { return scenes_; }
    std::size_t size() const noexcept { return scenes_.size(); }
    const SceneDefinition& operator[](std::size_t index) const noexcept { return scenes_[index]; }
    const SceneDefinition* find(std::string_view name) const noexcept;
    std::optional<std::size_t> index_of(std::string_view name) const noexcept;
    std::optional<std::size_t> index_of(const SceneDefinition* scene) const noexcept;

private:
    std::vector<SceneDefinition> scenes_;
};

}
