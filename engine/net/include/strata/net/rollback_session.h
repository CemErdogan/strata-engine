#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "strata/jobs/thread_pool.h"
#include "strata/net/rollback_peer.h"
#include "strata/net/session_settings.h"
#include "strata/net/session_types.h"
#include "strata/net/virtual_network.h"

namespace strata::net {

class RollbackSession {
public:
    static std::expected<std::unique_ptr<RollbackSession>, std::string> create(const SessionSettings& settings,
                                                                               jobs::ThreadPool* pool);

    RollbackSession(const SessionSettings& settings, jobs::ThreadPool* pool);
    RollbackSession(const RollbackSession&) = delete;
    RollbackSession& operator=(const RollbackSession&) = delete;

    void run_frame();
    SessionResult run();

    bool finished() const noexcept;
    SessionStatus status() const noexcept;
    std::uint64_t frame() const noexcept { return frame_; }
    const SessionSettings& settings() const noexcept { return settings_; }
    const RollbackPeer& peer(std::uint32_t index) const noexcept { return peers_[index]; }
    const VirtualNetwork& network() const noexcept { return network_; }

    const NetworkConditions& conditions() const noexcept { return network_.conditions(); }
    void set_conditions(const NetworkConditions& conditions) noexcept { network_.set_conditions(conditions); }
    void set_manual_command(std::uint32_t player, std::optional<std::uint64_t> command) noexcept {
        peers_[player].set_manual_command(command);
    }

    SessionView view() const;
    std::vector<ResimulationSample> resimulation_history() const;
    SessionResult result() const;

private:
    void record_frame();
    std::optional<Desync> earliest_desync() const noexcept;

    SessionSettings settings_;
    VirtualNetwork network_;
    std::array<RollbackPeer, session_peer_count> peers_;
    std::uint64_t frame_ = 0;
    std::vector<ResimulationSample> history_;
    std::size_t history_head_ = 0;
    std::vector<FrameSample> samples_;
    std::vector<Packet> inbox_;
};

std::expected<void, std::string> validate_settings(const SessionSettings& settings);

}
