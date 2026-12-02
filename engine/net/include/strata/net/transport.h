#pragma once

#include <cstdint>
#include <vector>

#include "strata/net/packet.h"

namespace strata::net {

class Transport {
public:
    Transport() = default;
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;
    virtual ~Transport() = default;

    virtual void advance_to_frame(std::uint64_t frame) = 0;
    virtual void send(std::uint32_t destination, Packet packet) = 0;
    virtual void receive(std::uint32_t destination, std::vector<Packet>& out) = 0;
};

}
