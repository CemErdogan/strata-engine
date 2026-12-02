#pragma once

#include <cstdint>

namespace strata::jobs {

struct TimingEvent {
    std::uint32_t label = 0;
    std::uint32_t worker = 0;
    std::uint64_t begin_ns = 0;
    std::uint64_t end_ns = 0;
};

}
