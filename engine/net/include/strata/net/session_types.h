#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "strata/net/network_conditions.h"
#include "strata/net/packet.h"
#include "strata/net/session_settings.h"
#include "strata/net/virtual_network.h"

namespace strata::net {

enum class PeerError : std::uint8_t { none, rollback_window_exceeded };

enum class SessionStatus : std::uint8_t {
    running,
    converged,
    hash_mismatch,
    desync_detected,
    rollback_window_exceeded,
    did_not_converge
};

std::string_view session_status_name(SessionStatus status) noexcept;

struct Desync {
    std::uint64_t tick = 0;
    std::uint64_t local_hash = 0;
    std::uint64_t remote_hash = 0;
    std::uint32_t detected_by = 0;

    friend bool operator==(const Desync&, const Desync&) = default;
};

struct PeerStats {
    std::uint64_t rollbacks = 0;
    std::uint64_t resimulated_ticks = 0;
    std::uint64_t max_resimulated = 0;
    std::uint64_t stalls = 0;
    std::uint64_t predicted_ticks = 0;
    std::uint64_t hash_checks = 0;
    std::uint64_t packets_sent = 0;
    std::uint64_t packets_received = 0;

    friend bool operator==(const PeerStats&, const PeerStats&) = default;
};

struct PeerView {
    std::uint32_t player = 0;
    std::uint64_t predicted_tick = 0;
    std::uint64_t confirmed_tick = 0;
    std::uint64_t remote_frontier = 0;
    std::uint32_t last_frame_resimulated = 0;
    bool stalled_last_frame = false;
    PeerStats stats;
    std::optional<HashReport> last_confirmed_hash;
    std::uint64_t current_hash = 0;
    std::optional<Desync> desync;
    PeerError error = PeerError::none;
};

struct ResimulationSample {
    std::uint64_t frame = 0;
    std::array<std::uint32_t, session_peer_count> resimulated{};
};

inline constexpr std::size_t resimulation_history_capacity = 600;

struct SessionView {
    NetworkConditions conditions;
    NetworkStats network;
    std::uint64_t frame = 0;
    std::uint64_t target_ticks = 0;
    std::uint32_t input_delay = 0;
    std::uint32_t rollback_window = 0;
    std::array<PeerView, session_peer_count> peers;
    std::vector<ResimulationSample> resimulation_history;
    std::optional<Desync> desync;
    SessionStatus status = SessionStatus::running;
};

struct FrameSample {
    std::uint64_t frame = 0;
    std::uint32_t peer = 0;
    std::uint64_t tick = 0;
    std::uint64_t confirmed_tick = 0;
    std::uint64_t remote_frontier = 0;
    std::uint32_t resimulated = 0;
    std::uint64_t rollbacks = 0;
    bool stalled = false;
};

struct SessionResult {
    SessionStatus status = SessionStatus::running;
    std::uint64_t frames = 0;
    std::array<PeerStats, session_peer_count> peers{};
    std::array<std::uint64_t, session_peer_count> final_hashes{};
    std::array<std::uint64_t, session_peer_count> final_ticks{};
    std::uint64_t rollbacks = 0;
    std::uint64_t resimulated_ticks = 0;
    std::uint64_t max_resimulated = 0;
    std::uint64_t stalls = 0;
    std::uint64_t hash_checks = 0;
    std::uint64_t expected_hash_checks = 0;
    NetworkStats network;
    std::optional<Desync> desync;
    std::vector<FrameSample> samples;

    double mean_resimulated() const noexcept {
        return rollbacks == 0 ? 0.0 : static_cast<double>(resimulated_ticks) / static_cast<double>(rollbacks);
    }
};

}
