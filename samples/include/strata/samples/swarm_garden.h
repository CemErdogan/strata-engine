#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "strata/ecs/entity.h"
#include "strata/sim/color8.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::samples::garden {

inline constexpr std::string_view scene_name = "swarm-garden";
inline constexpr std::uint32_t default_agent_count = 200000;
inline constexpr std::uint32_t species_count = 4;
inline constexpr std::uint32_t predator_species = 3;
inline constexpr std::uint32_t predator_period = 50;

inline constexpr std::array<std::string_view, species_count> species_names = {"Glimmer", "Fern", "Orchid",
                                                                              "Shrike"};

inline constexpr std::array<sim::Color8, species_count> species_colors = {
    sim::Color8{92, 220, 212, 255}, sim::Color8{170, 222, 104, 255}, sim::Color8{178, 150, 255, 255},
    sim::Color8{255, 104, 66, 255}};

inline constexpr std::array<sim::SceneParameter, 3> parameters = {{
    sim::SceneParameter{"scripted_pointer", sim::ParameterKind::integer, 1.0, 0.0, 1.0},
    sim::SceneParameter{"pointer_strength", sim::ParameterKind::real, 1.0, 0.0, 3.0},
    sim::SceneParameter{"wander", sim::ParameterKind::real, 40.0, 0.0, 200.0},
}};

constexpr std::uint32_t species_of(std::uint32_t logical_id) noexcept {
    const std::uint32_t slot = logical_id % predator_period;
    return slot == 0 ? predator_species : (slot - 1) % predator_species;
}

struct PointerCommand {
    float x = 0.0F;
    float y = 0.0F;
    bool attract = false;
    bool repel = false;

    friend constexpr bool operator==(const PointerCommand&, const PointerCommand&) = default;
};

constexpr ecs::Entity control_entity() noexcept { return ecs::Entity{0, 0}; }

std::uint64_t encode_pointer(const PointerCommand& command, const sim::WorldExtent& extent) noexcept;
PointerCommand decode_pointer(std::uint64_t bits, const sim::WorldExtent& extent) noexcept;
sim::ComponentEdit pointer_edit(std::uint64_t bits) noexcept;
std::uint64_t pointer_bits(const sim::SceneSimulation& simulation) noexcept;
sim::WorldExtent extent_of(const sim::SceneSimulation& simulation);

struct Summary {
    std::array<std::uint32_t, species_count> species{};
    std::uint32_t agents = 0;
    std::uint32_t startled = 0;
    std::uint32_t resting = 0;
    std::uint64_t catches = 0;
};

Summary summarize(const sim::SceneSimulation& simulation);
std::uint32_t peak_cell_population(const sim::SceneSimulation& simulation) noexcept;

void setup_scene(sim::SceneSimulation& simulation);
void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out);
void collect_view_draw_list(const sim::SceneSimulation& simulation, const sim::DrawView& view, sim::DrawList& out);

}
