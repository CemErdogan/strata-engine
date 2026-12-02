#pragma once

#include <cstdint>
#include <span>

#include "strata/sim/input_frame.h"

namespace strata::sim {

enum class InputScript : std::uint8_t { varied, steady };

struct PlayerInputBinding {
    std::uint32_t player_count = 0;
    ComponentEdit (*input_edit)(std::uint32_t player, std::uint64_t command) = nullptr;
    std::uint64_t (*scripted_command)(std::uint64_t seed, std::uint32_t player, std::uint64_t tick,
                                      InputScript script) = nullptr;
    std::span<const double> session_parameters{};
};

InputFrame player_input_frame(const PlayerInputBinding& binding, std::uint64_t tick,
                              std::span<const std::uint64_t> commands);

}
