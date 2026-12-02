#include "strata/sim/player_input.h"

#include <algorithm>
#include <cstddef>

namespace strata::sim {

InputFrame player_input_frame(const PlayerInputBinding& binding, std::uint64_t tick,
                              std::span<const std::uint64_t> commands) {
    InputFrame frame;
    frame.tick = tick;
    const std::size_t count = std::min<std::size_t>(binding.player_count, commands.size());
    frame.edits.reserve(count);
    for (std::size_t player = 0; player < count; ++player) {
        frame.edits.push_back(binding.input_edit(static_cast<std::uint32_t>(player), commands[player]));
    }
    return frame;
}

}
