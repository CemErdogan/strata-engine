#pragma once

#include <span>

#include "strata/sim/scene.h"

namespace strata::sim {

std::span<const SceneDefinition> builtin_scenes() noexcept;

}
