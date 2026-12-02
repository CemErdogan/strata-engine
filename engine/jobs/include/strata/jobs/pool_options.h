#pragma once

#include <cstddef>
#include <cstdint>

namespace strata::jobs {

struct PoolOptions {
    std::uint32_t thread_count = 1;
    std::uint32_t spin_rounds = 2048;
    std::uint32_t yield_rounds = 8;
    std::uint32_t timing_capacity_log2 = 14;
    std::size_t deque_capacity = 256;
    bool record_timing = true;
};

}
