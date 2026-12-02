#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "strata/core/pcg32.h"
#include "strata/net/network_conditions.h"
#include "strata/net/transport.h"

namespace strata::net {

struct NetworkStats {
    std::uint64_t sent = 0;
    std::uint64_t lost = 0;
    std::uint64_t delivered = 0;
    std::uint64_t reordered = 0;

    friend bool operator==(const NetworkStats&, const NetworkStats&) = default;
};

std::uint64_t frame_time_us(std::uint64_t frame) noexcept;

class VirtualNetwork final : public Transport {
public:
    VirtualNetwork(std::uint64_t seed, const NetworkConditions& conditions, std::uint32_t peer_count = 2);

    void set_conditions(const NetworkConditions& conditions) noexcept { conditions_ = conditions; }
    const NetworkConditions& conditions() const noexcept { return conditions_; }

    void advance_to_frame(std::uint64_t frame) override;
    void send(std::uint32_t destination, Packet packet) override;
    void receive(std::uint32_t destination, std::vector<Packet>& out) override;

    std::uint64_t frame() const noexcept { return frame_; }
    std::uint64_t now_us() const noexcept { return frame_time_us(frame_); }
    const NetworkStats& stats() const noexcept { return stats_; }
    std::size_t in_flight() const noexcept;

private:
    struct Flight {
        std::uint64_t deliver_us = 0;
        std::uint64_t order = 0;
        Packet packet;
    };

    struct Link {
        core::Pcg32 random;
        std::uint64_t last_in_order_us = 0;
        std::uint64_t highest_delivered_order = 0;
        bool delivered_any = false;
        std::vector<Flight> flights;
    };

    Link& link(std::uint32_t source, std::uint32_t destination) noexcept;
    std::uint64_t delivery_time_us(Link& link);

    NetworkConditions conditions_;
    std::uint32_t peer_count_ = 2;
    std::uint64_t frame_ = 0;
    std::uint64_t next_order_ = 0;
    NetworkStats stats_;
    std::vector<Link> links_;
};

}
