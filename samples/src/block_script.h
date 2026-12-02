#pragma once

#include <vector>

#include "strata/samples/last_block.h"

namespace strata::samples::block {

inline constexpr std::uint64_t script_first_tick = 2;
inline constexpr std::uint64_t script_order_interval = 8;
inline constexpr std::uint64_t script_paced_orders = 32;
inline constexpr std::uint64_t script_start_delay = 45;
inline constexpr std::uint64_t script_move_interval = 420;
inline constexpr std::uint64_t script_road_move_offset = 300;
inline constexpr std::uint32_t script_move_count = 6;

std::vector<ScriptedCommand> make_scripted_plan(const CityMap& city, const FlowField& field,
                                                const BlockParameters& block_parameters);

}
