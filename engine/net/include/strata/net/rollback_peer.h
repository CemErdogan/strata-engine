#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

#include "strata/jobs/thread_pool.h"
#include "strata/net/input_queue.h"
#include "strata/net/packet.h"
#include "strata/net/session_settings.h"
#include "strata/net/session_types.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/scene.h"

namespace strata::net {

class RollbackPeer {
public:
    RollbackPeer(const SessionSettings& settings, std::uint32_t local_player, jobs::ThreadPool* pool);

    RollbackPeer(const RollbackPeer&) = delete;
    RollbackPeer& operator=(const RollbackPeer&) = delete;
    RollbackPeer(RollbackPeer&&) = default;
    RollbackPeer& operator=(RollbackPeer&&) = default;

    void begin_frame() noexcept;
    void sample_local_input();
    void set_manual_command(std::optional<std::uint64_t> command) noexcept { manual_command_ = command; }
    Packet build_packet();
    void receive(const Packet& packet);
    void reconcile();
    void advance();

    std::uint32_t local_player() const noexcept { return local_player_; }
    std::uint32_t remote_player() const noexcept { return remote_player_; }
    std::uint64_t tick() const noexcept { return state_.tick; }
    std::uint64_t confirmed_tick() const noexcept;
    std::uint64_t remote_frontier() const noexcept { return queues_[remote_player_].frontier(); }
    bool finished() const noexcept;
    PeerError error() const noexcept { return error_; }
    const PeerStats& stats() const noexcept { return stats_; }
    std::uint32_t last_frame_resimulated() const noexcept { return frame_resimulated_; }
    bool stalled_last_frame() const noexcept { return frame_stalled_; }
    const std::optional<Desync>& desync() const noexcept { return desync_; }
    std::optional<HashReport> last_confirmed_hash() const noexcept { return last_published_; }
    std::size_t held_hash_reports() const noexcept {
        return unacked_reports_.size() + own_reports_.size() + remote_reports_.size();
    }
    std::uint64_t current_hash() const noexcept;
    const InputQueue& queue(std::uint32_t player) const noexcept { return queues_[player]; }
    const sim::SceneState& scene_state() const noexcept { return state_; }
    PeerView view() const;

private:
    sim::InputFrame frame_for_tick(std::uint64_t tick);
    void step_one(const sim::InputFrame& frame);
    void record_checkpoint();
    bool is_checkpoint(std::uint64_t tick) const noexcept;
    std::uint64_t next_checkpoint_after(std::uint64_t tick) const noexcept;
    void publish_confirmed_hashes();
    void compare_reports(std::uint64_t tick);
    void acknowledge_reports(std::uint64_t remote_frontier) noexcept;
    void accept_remote_report(const HashReport& report);
    bool hash_exchange_complete() const noexcept;
    void note_remote_command(std::uint64_t tick, std::uint64_t command);

    SessionSettings settings_;
    const sim::SceneDefinition* scene_ = nullptr;
    const sim::PlayerInputBinding* binding_ = nullptr;
    std::uint32_t local_player_ = 0;
    std::uint32_t remote_player_ = 1;
    sim::SceneState state_;
    std::array<InputQueue, session_peer_count> queues_;
    std::vector<std::uint64_t> simulated_remote_;
    std::optional<std::uint64_t> pending_rollback_;
    std::uint64_t remote_has_inputs_until_ = 0;
    std::uint64_t next_sequence_ = 0;
    std::map<std::uint64_t, std::uint64_t> checkpoint_hashes_;
    std::uint64_t next_publish_tick_ = 0;
    std::deque<HashReport> unacked_reports_;
    std::optional<HashReport> last_published_;
    std::uint64_t remote_report_frontier_ = 0;
    std::map<std::uint64_t, std::uint64_t> own_reports_;
    std::map<std::uint64_t, std::uint64_t> remote_reports_;
    std::optional<Desync> desync_;
    PeerError error_ = PeerError::none;
    std::optional<std::uint64_t> manual_command_;
    PeerStats stats_;
    std::uint32_t frame_resimulated_ = 0;
    bool frame_stalled_ = false;
    bool next_publish_valid_ = true;
};

}
