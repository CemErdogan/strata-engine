#include "strata/sim/scene_registry.h"

#include <array>

#include "strata/sim/arena_scene.h"
#include "strata/sim/palette.h"
#include "strata/sim/particles_scene.h"
#include "strata/sim/rubble_scene.h"
#include "strata/sim/swarm_scene.h"

namespace strata::sim {
namespace {

void setup_blank(SceneSimulation&) {}

constexpr std::array<SceneDefinition, 5> scenes = {{
    SceneDefinition{"blank", Color8{18, 22, 30, 255}, 0, &setup_blank},
    SceneDefinition{"particles", Color8{12, 14, 24, 255}, particles_default_entity_count, &setup_particles_scene,
                    WorldExtent{1280.0F, 720.0F}, std::span<const SceneParameter>(particles_parameters),
                    &collect_particles_draw_list},
    SceneDefinition{"swarm", Color8{10, 16, 20, 255}, swarm_default_entity_count, &setup_swarm_scene,
                    swarm_default_extent, std::span<const SceneParameter>(swarm_parameters), &collect_swarm_draw_list, &swarm_extent},
    SceneDefinition{"rubble", palette::dominant, rubble_default_entity_count, &setup_rubble_scene,
                    rubble_default_extent, std::span<const SceneParameter>(rubble_parameters), &collect_rubble_draw_list,
                    &rubble_extent},
    SceneDefinition{"arena", palette::dominant, arena::default_entity_count, &arena::setup_scene,
                    arena::default_extent, std::span<const SceneParameter>(arena::parameters), &arena::collect_draw_list,
                    nullptr, &arena::input_binding},
}};

}

std::span<const SceneDefinition> builtin_scenes() noexcept {
    return scenes;
}

}
