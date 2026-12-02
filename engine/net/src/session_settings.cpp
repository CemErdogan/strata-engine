#include "strata/net/session_settings.h"

#include "strata/core/integer_mix.h"

namespace strata::net {

std::uint64_t frame_limit(const SessionSettings& settings) noexcept {
    if (settings.max_frames != 0) {
        return settings.max_frames;
    }
    return settings.ticks * 4 + 1200;
}

std::uint64_t checkpoint_count(const SessionSettings& settings) noexcept {
    const std::uint64_t multiples = settings.ticks / settings.hash_interval + 1;
    return settings.ticks % settings.hash_interval == 0 ? multiples : multiples + 1;
}

std::uint64_t network_seed(std::uint64_t session_seed) noexcept {
    return core::combine64(session_seed, 0x6e6574776f726bULL);
}

}
