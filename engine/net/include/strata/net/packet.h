#pragma once

#include <cstdint>
#include <vector>

namespace strata::net {

struct HashReport {
    std::uint64_t tick = 0;
    std::uint64_t hash = 0;

    friend bool operator==(const HashReport&, const HashReport&) = default;
};

struct Packet {
    std::uint32_t sender = 0;
    std::uint64_t sequence = 0;
    std::uint64_t sender_tick = 0;
    std::uint64_t input_ack = 0;
    std::uint64_t hash_ack = 0;
    std::uint64_t first_tick = 0;
    std::vector<std::uint64_t> commands;
    std::vector<HashReport> hashes;
};

}
