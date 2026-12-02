#include "strata/net/virtual_network.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "strata/core/assertion.h"
#include "strata/core/integer_mix.h"
#include "strata/sim/fixed_step_loop.h"

namespace strata::net {
namespace {

constexpr std::uint64_t microseconds_per_second = 1000000;
constexpr std::uint64_t microseconds_per_millisecond = 1000;
constexpr std::uint64_t link_stream_salt = 0x6e65744c696e6bULL;

std::uint64_t probability_threshold(double probability) noexcept {
    if (!(probability > 0.0)) {
        return 0;
    }
    if (probability >= 1.0) {
        return std::uint64_t{1} << 32U;
    }
    return static_cast<std::uint64_t>(probability * 4294967296.0);
}

bool roll_below(core::Pcg32& random, std::uint64_t threshold) noexcept {
    return static_cast<std::uint64_t>(random.next_u32()) < threshold;
}

}

std::uint64_t frame_time_us(std::uint64_t frame) noexcept {
    return frame * microseconds_per_second / sim::ticks_per_second;
}

VirtualNetwork::VirtualNetwork(std::uint64_t seed, const NetworkConditions& conditions, std::uint32_t peer_count)
    : conditions_(conditions), peer_count_(peer_count) {
    STRATA_ASSERT_MSG(peer_count >= 2, "a network connects at least two peers");
    links_.resize(static_cast<std::size_t>(peer_count) * peer_count);
    for (std::uint32_t source = 0; source < peer_count; ++source) {
        for (std::uint32_t destination = 0; destination < peer_count; ++destination) {
            const std::uint64_t link_index = static_cast<std::uint64_t>(source) * peer_count + destination;
            link(source, destination).random =
                core::Pcg32(core::combine64(seed, link_index), core::combine64(link_stream_salt, link_index));
        }
    }
}

VirtualNetwork::Link& VirtualNetwork::link(std::uint32_t source, std::uint32_t destination) noexcept {
    return links_[static_cast<std::size_t>(source) * peer_count_ + destination];
}

void VirtualNetwork::advance_to_frame(std::uint64_t frame) {
    STRATA_ASSERT_MSG(frame >= frame_, "the virtual network clock only moves forward");
    frame_ = frame;
}

std::uint64_t VirtualNetwork::delivery_time_us(Link& route) {
    const std::uint64_t send_us = now_us();
    const std::uint64_t jitter_us = static_cast<std::uint64_t>(conditions_.jitter_ms) * microseconds_per_millisecond;
    const std::uint64_t latency_us = static_cast<std::uint64_t>(conditions_.latency_ms) * microseconds_per_millisecond;
    const std::uint64_t jitter_draw = route.random.bounded(static_cast<std::uint32_t>(2 * jitter_us + 1));
    const bool keeps_order = !roll_below(route.random, probability_threshold(conditions_.reorder));
    std::uint64_t deliver_us = send_us + latency_us + jitter_draw;
    deliver_us = deliver_us > send_us + jitter_us ? deliver_us - jitter_us : send_us;
    if (keeps_order) {
        deliver_us = std::max(deliver_us, route.last_in_order_us);
        route.last_in_order_us = deliver_us;
    }
    return deliver_us;
}

void VirtualNetwork::send(std::uint32_t destination, Packet packet) {
    STRATA_ASSERT(destination < peer_count_ && packet.sender < peer_count_);
    Link& route = link(packet.sender, destination);
    ++stats_.sent;
    const bool lost = roll_below(route.random, probability_threshold(conditions_.loss));
    const std::uint64_t deliver_us = delivery_time_us(route);
    if (lost) {
        ++stats_.lost;
        return;
    }
    route.flights.push_back(Flight{deliver_us, next_order_++, std::move(packet)});
}

void VirtualNetwork::receive(std::uint32_t destination, std::vector<Packet>& out) {
    STRATA_ASSERT(destination < peer_count_);
    out.clear();
    const std::uint64_t now = now_us();
    std::vector<Flight> due;
    for (std::uint32_t source = 0; source < peer_count_; ++source) {
        Link& route = link(source, destination);
        auto split = std::stable_partition(route.flights.begin(), route.flights.end(),
                                           [now](const Flight& flight) { return flight.deliver_us > now; });
        for (auto flight = split; flight != route.flights.end(); ++flight) {
            due.push_back(std::move(*flight));
        }
        route.flights.erase(split, route.flights.end());
    }
    std::sort(due.begin(), due.end(), [](const Flight& left, const Flight& right) {
        return left.deliver_us != right.deliver_us ? left.deliver_us < right.deliver_us : left.order < right.order;
    });
    for (Flight& flight : due) {
        Link& route = link(flight.packet.sender, destination);
        if (route.delivered_any && flight.order < route.highest_delivered_order) {
            ++stats_.reordered;
        } else {
            route.highest_delivered_order = flight.order;
            route.delivered_any = true;
        }
        ++stats_.delivered;
        out.push_back(std::move(flight.packet));
    }
}

std::size_t VirtualNetwork::in_flight() const noexcept {
    std::size_t count = 0;
    for (const Link& route : links_) {
        count += route.flights.size();
    }
    return count;
}

}
