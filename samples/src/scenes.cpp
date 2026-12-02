#include "strata/samples/scenes.h"

#include <array>

#include "strata/samples/echo_arena.h"
#include "strata/samples/last_block.h"
#include "strata/samples/rubble_towers.h"
#include "strata/samples/swarm_garden.h"
#include "strata/sim/palette.h"

namespace strata::samples {
namespace {

constexpr std::array<sim::SceneDefinition, 4> sample_scenes = {{
    sim::SceneDefinition{garden::scene_name, sim::Color8{6, 9, 11, 255}, garden::default_agent_count,
                         &garden::setup_scene, sim::WorldExtent{4472.0F, 4472.0F},
                         std::span<const sim::SceneParameter>(garden::parameters), &garden::collect_draw_list,
                         &garden::extent_of, nullptr, nullptr, nullptr, &garden::collect_view_draw_list},
    sim::SceneDefinition{towers::scene_name, sim::palette::dominant, towers::default_block_count,
                         &towers::setup_scene, sim::WorldExtent{160.0F, 100.0F},
                         std::span<const sim::SceneParameter>(towers::parameters), &towers::collect_draw_list,
                         &towers::extent_of, nullptr, nullptr, nullptr, &towers::collect_view_draw_list},
    sim::SceneDefinition{echo::scene_name, sim::palette::dominant, echo::default_entity_count,
                         &echo::setup_scene, sim::WorldExtent{echo::arena_width, echo::arena_height},
                         std::span<const sim::SceneParameter>(echo::parameters), &echo::collect_draw_list,
                         &echo::extent_of, &echo::input_binding},
    sim::SceneDefinition{block::scene_name, sim::Color8{7, 9, 13, 255}, block::default_entity_count,
                         &block::setup_scene, sim::WorldExtent{768.0F, 768.0F},
                         std::span<const sim::SceneParameter>(block::parameters), &block::collect_draw_list,
                         &block::extent_of, nullptr, &block::scripted_input, &block::describe,
                         &block::collect_view_draw_list, &block::waits_for_input},
}};

}

std::span<const sim::SceneDefinition> scenes() noexcept {
    return sample_scenes;
}

}
