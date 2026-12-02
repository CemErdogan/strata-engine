#pragma once

#include <span>

#include "strata/studio/scene_hooks.h"

namespace strata::samples_ui {

std::span<const studio::SceneHooks> scene_hooks() noexcept;

}
