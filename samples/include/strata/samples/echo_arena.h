#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#include "strata/ecs/entity.h"
#include "strata/sim/color8.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/palette.h"
#include "strata/sim/player_input.h"
#include "strata/sim/scene.h"
#include "strata/sim/scene_simulation.h"

namespace strata::samples::echo {

inline constexpr std::string_view scene_name = "echo-arena";
inline constexpr std::uint32_t player_count = 2;
inline constexpr std::uint32_t default_entity_count = player_count;
inline constexpr float arena_width = 360.0F;
inline constexpr float arena_height = 220.0F;
inline constexpr std::uint32_t starting_health = 3;
inline constexpr std::uint32_t round_pause_ticks = 90;
inline constexpr std::uint32_t pillar_count = 3;
inline constexpr std::uint32_t hurt_flash_ticks = 20;
inline constexpr float wall_thickness = 9.0F;
inline constexpr std::uint64_t script_segment_ticks = 40;

inline constexpr std::array<sim::SceneParameter, 2> parameters = {{
    sim::SceneParameter{"autopilot", sim::ParameterKind::integer, 1.0, 0.0, 1.0},
    sim::SceneParameter{"shot_speed", sim::ParameterKind::real, 220.0, 60.0, 600.0},
}};

inline constexpr std::array<double, 2> session_parameters = {0.0, 220.0};

struct Command {
    std::int8_t move_x = 0;
    std::int8_t move_y = 0;
    std::uint16_t aim = 0;
    bool fire = false;
    bool dash = false;
    bool lock_on = false;

    friend constexpr bool operator==(const Command&, const Command&) = default;
};

constexpr std::uint64_t fire_bit = 1ULL << 32U;
constexpr std::uint64_t dash_bit = 1ULL << 33U;
constexpr std::uint64_t lock_bit = 1ULL << 34U;

constexpr std::uint64_t encode_command(const Command& command) noexcept {
    return static_cast<std::uint64_t>(static_cast<std::uint8_t>(command.move_x)) |
           (static_cast<std::uint64_t>(static_cast<std::uint8_t>(command.move_y)) << 8U) |
           (static_cast<std::uint64_t>(command.aim) << 16U) | (command.fire ? fire_bit : 0ULL) |
           (command.dash ? dash_bit : 0ULL) | (command.lock_on ? lock_bit : 0ULL);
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
    command.fire = (bits & fire_bit) != 0U;
    command.dash = (bits & dash_bit) != 0U;
    command.lock_on = (bits & lock_bit) != 0U;
    return command;
}

constexpr ecs::Entity avatar_entity(std::uint32_t player) noexcept { return ecs::Entity{player, 0}; }

sim::ComponentEdit control_edit(std::uint32_t player, std::uint64_t command) noexcept;
std::uint64_t scripted_command(std::uint64_t seed, std::uint32_t player, std::uint64_t tick,
                               sim::InputScript script) noexcept;

inline constexpr sim::PlayerInputBinding input_binding{player_count, &control_edit, &scripted_command,
                                                       std::span<const double>(session_parameters)};

struct Pillar {
    float x = 0.0F;
    float y = 0.0F;
    float half = 0.0F;
};

inline constexpr std::array<Pillar, pillar_count> pillars = {{
    Pillar{180.0F, 110.0F, 16.0F},
    Pillar{180.0F, 36.0F, 12.0F},
    Pillar{180.0F, 184.0F, 12.0F},
}};

inline constexpr std::array<sim::Color8, player_count> player_colors = {sim::palette::accent_one,
                                                                        sim::palette::accent_two};

struct Summary {
    std::array<std::uint32_t, player_count> score{};
    std::array<std::uint32_t, player_count> health{};
    std::array<std::uint32_t, player_count> hits_taken{};
    std::array<std::uint32_t, player_count> shots_fired{};
    std::array<bool, player_count> dash_ready{};
    std::array<bool, player_count> dashing{};
    std::array<std::uint32_t, player_count> hurt{};
    std::array<float, player_count> x{};
    std::array<float, player_count> y{};
    std::array<float, player_count> aim_x{};
    std::array<float, player_count> aim_y{};
    std::uint32_t round = 1;
    std::uint32_t round_timer = 0;
    std::uint32_t round_age = 0;
    std::uint32_t last_winner = 0;
    std::uint32_t projectiles = 0;
};

Summary summarize(const sim::SceneSimulation& simulation);
sim::WorldExtent extent_of(const sim::SceneSimulation& simulation);
void setup_scene(sim::SceneSimulation& simulation);
void collect_draw_list(const sim::SceneSimulation& simulation, sim::DrawList& out);

}
