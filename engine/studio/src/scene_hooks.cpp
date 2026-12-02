#include "strata/studio/scene_hooks.h"

namespace strata::studio {

const SceneHooks* find_scene_hooks(std::span<const SceneHooks> hooks, std::string_view scene) noexcept {
    for (const SceneHooks& entry : hooks) {
        if (entry.scene == scene) {
            return &entry;
        }
    }
    return nullptr;
}

}
