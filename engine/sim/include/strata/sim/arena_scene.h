#pragma once

#include <array>
#include <cstdint>

#include "strata/ecs/entity.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/player_input.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::sim::arena {

inline constexpr std::uint32_t player_count = 2;
inline constexpr std::uint32_t default_entity_count = player_count;
inline constexpr WorldExtent default_extent{640.0F, 360.0F};

inline constexpr std::array<SceneParameter, 2> parameters = {{
    SceneParameter{"autopilot", ParameterKind::integer, 1.0, 0.0, 1.0},
    SceneParameter{"projectile_speed", ParameterKind::real, 360.0, 60.0, 900.0},
}};

inline constexpr std::array<double, 2> session_parameters = {0.0, 360.0};

struct Command {
    std::int8_t move_x = 0;
    std::int8_t move_y = 0;
    std::uint16_t aim = 0;
    bool fire = false;

    friend constexpr bool operator==(const Command&, const Command&) = default;
};

constexpr std::uint64_t encode_command(const Command& command) noexcept {
    return static_cast<std::uint64_t>(static_cast<std::uint8_t>(command.move_x)) |
           (static_cast<std::uint64_t>(static_cast<std::uint8_t>(command.move_y)) << 8U) |
           (static_cast<std::uint64_t>(command.aim) << 16U) | (static_cast<std::uint64_t>(command.fire ? 1U : 0U) << 32U);
}

constexpr std::int8_t direction_of(std::uint64_t byte) noexcept {
    const auto value = static_cast<std::int8_t>(static_cast<std::uint8_t>(byte & 0xffU));
    return value > 0 ? std::int8_t{1} : (value < 0 ? std::int8_t{-1} : std::int8_t{0});
}

constexpr Command decode_command(std::uint64_t bits) noexcept {
    Command command;
    command.move_x = direction_of(bits);
    command.move_y = direction_of(bits >> 8U);
    command.aim = static_cast<std::uint16_t>((bits >> 16U) & 0xffffU);
    command.fire = ((bits >> 32U) & 1U) != 0U;
    return command;
}

constexpr ecs::Entity avatar_entity(std::uint32_t player) noexcept { return ecs::Entity{player, 0}; }

ComponentEdit control_edit(std::uint32_t player, std::uint64_t command) noexcept;
std::uint64_t scripted_command(std::uint64_t seed, std::uint32_t player, std::uint64_t tick, InputScript script) noexcept;

inline constexpr PlayerInputBinding input_binding{player_count, &control_edit, &scripted_command,
                                                  std::span<const double>(session_parameters)};

struct ScoreView {
    std::array<std::uint32_t, player_count> hits{};
    std::array<std::uint32_t, player_count> shots{};
    std::uint32_t projectiles = 0;
};

void setup_scene(SceneSimulation& simulation);
void collect_draw_list(const SceneSimulation& simulation, DrawList& out);
ScoreView score(const SceneSimulation& simulation);

}
