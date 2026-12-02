#pragma once

#include <span>

#include "strata/sim/scene.h"

namespace strata::samples {

std::span<const sim::SceneDefinition> scenes() noexcept;

}
