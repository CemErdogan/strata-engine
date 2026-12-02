#include "strata/samples_ui/scene_hooks.h"

#include <array>

#include "strata/samples_ui/arena_hooks.h"
#include "strata/samples_ui/echo_arena_hooks.h"
#include "strata/samples_ui/last_block_hooks.h"
#include "strata/samples_ui/rubble_towers_hooks.h"
#include "strata/samples_ui/swarm_garden_hooks.h"

namespace strata::samples_ui {

std::span<const studio::SceneHooks> scene_hooks() noexcept {
    static const std::array<studio::SceneHooks, 5> hooks = {swarm_garden_hooks(), rubble_towers_hooks(), echo_arena_hooks(),
                                                             last_block_hooks(), arena_hooks()};
    return hooks;
}

}
