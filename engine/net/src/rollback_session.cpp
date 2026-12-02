#include "strata/net/rollback_session.h"

#include <algorithm>
#include <utility>

#include "strata/core/assertion.h"

namespace strata::net {

std::string_view session_status_name(SessionStatus status) noexcept {
    switch (status) {
    case SessionStatus::running:
        return "running";
    case SessionStatus::converged:
        return "converged";
    case SessionStatus::hash_mismatch:
        return "hash_mismatch";
    case SessionStatus::desync_detected:
        return "desync_detected";
    case SessionStatus::rollback_window_exceeded:
        return "rollback_window_exceeded";
    case SessionStatus::did_not_converge:
        return "did_not_converge";
    }
    return "unknown";
}

std::expected<void, std::string> validate_settings(const SessionSettings& settings) {
    if (settings.scene == nullptr) {
        return std::unexpected("the session needs a scene");
    }
    if (settings.scene->player_inputs == nullptr) {
        return std::unexpected("scene '" + std::string(settings.scene->name) + "' has no player input binding");
    }
    const sim::PlayerInputBinding& binding = *settings.scene->player_inputs;
    if (binding.player_count != session_peer_count || binding.input_edit == nullptr ||
        binding.scripted_command == nullptr) {
        return std::unexpected("scene '" + std::string(settings.scene->name) + "' does not bind two players");
    }
    if (settings.ticks == 0) {
        return std::unexpected("the session needs at least one tick");
    }
    if (settings.rollback_window == 0 || settings.rollback_window > max_rollback_window) {
        return std::unexpected("the rollback window must be between 1 and " + std::to_string(max_rollback_window));
    }
    if (settings.hash_interval == 0 || settings.max_inputs_per_packet == 0 || settings.hash_reports_per_packet == 0) {
        return std::unexpected("hash interval, inputs per packet and hash reports per packet must be positive");
    }
    if (settings.conditions.latency_ms > max_latency_ms || settings.conditions.jitter_ms > max_jitter_ms) {
        return std::unexpected("latency and jitter are limited to 10000 ms");
    }
    if (!(settings.conditions.loss >= 0.0 && settings.conditions.loss <= 1.0) ||
        !(settings.conditions.reorder >= 0.0 && settings.conditions.reorder <= 1.0)) {
        return std::unexpected("loss and reorder are probabilities between 0 and 1");
    }
    if (settings.corruption && settings.corruption->peer >= session_peer_count) {
        return std::unexpected("the corrupted peer must be 0 or 1");
    }
    return {};
}

std::expected<std::unique_ptr<RollbackSession>, std::string> RollbackSession::create(const SessionSettings& settings,
                                                                                      jobs::ThreadPool* pool) {
    if (auto valid = validate_settings(settings); !valid) {
        return std::unexpected(valid.error());
    }
    return std::make_unique<RollbackSession>(settings, pool);
}

RollbackSession::RollbackSession(const SessionSettings& settings, jobs::ThreadPool* pool)
    : settings_(settings),
      network_(network_seed(settings.seed), settings.conditions, session_peer_count),
      peers_{RollbackPeer(settings, 0, pool), RollbackPeer(settings, 1, pool)} {
    STRATA_ASSERT_MSG(validate_settings(settings).has_value(), "rollback session settings must be valid");
    history_.reserve(resimulation_history_capacity);
}

void RollbackSession::run_frame() {
    network_.advance_to_frame(frame_);
    for (RollbackPeer& peer : peers_) {
        peer.begin_frame();
        peer.sample_local_input();
        network_.send(peer.remote_player(), peer.build_packet());
    }
    for (std::uint32_t index = 0; index < session_peer_count; ++index) {
        network_.receive(index, inbox_);
        for (const Packet& packet : inbox_) {
            peers_[index].receive(packet);
        }
        peers_[index].reconcile();
    }
    for (RollbackPeer& peer : peers_) {
        peer.advance();
    }
    record_frame();
    ++frame_;
}

void RollbackSession::record_frame() {
    ResimulationSample sample;
    sample.frame = frame_;
    for (std::uint32_t index = 0; index < session_peer_count; ++index) {
        sample.resimulated[index] = peers_[index].last_frame_resimulated();
    }
    if (history_.size() < resimulation_history_capacity) {
        history_.push_back(sample);
    } else {
        history_[history_head_] = sample;
        history_head_ = (history_head_ + 1) % resimulation_history_capacity;
    }
    if (!settings_.record_frames) {
        return;
    }
    for (std::uint32_t index = 0; index < session_peer_count; ++index) {
        const RollbackPeer& peer = peers_[index];
        samples_.push_back(FrameSample{frame_, index, peer.tick(), peer.confirmed_tick(), peer.remote_frontier(),
                                       peer.last_frame_resimulated(), peer.stats().rollbacks,
                                       peer.stalled_last_frame()});
    }
}

bool RollbackSession::finished() const noexcept {
    return std::all_of(peers_.begin(), peers_.end(), [](const RollbackPeer& peer) { return peer.finished(); });
}

std::optional<Desync> RollbackSession::earliest_desync() const noexcept {
    std::optional<Desync> earliest;
    for (const RollbackPeer& peer : peers_) {
        const std::optional<Desync>& found = peer.desync();
        if (found && (!earliest || found->tick < earliest->tick)) {
            earliest = found;
        }
    }
    return earliest;
}

SessionStatus RollbackSession::status() const noexcept {
    for (const RollbackPeer& peer : peers_) {
        if (peer.error() == PeerError::rollback_window_exceeded) {
            return SessionStatus::rollback_window_exceeded;
        }
    }
    if (!finished()) {
        return frame_ >= frame_limit(settings_) ? SessionStatus::did_not_converge : SessionStatus::running;
    }
    if (peers_[0].current_hash() != peers_[1].current_hash()) {
        return SessionStatus::hash_mismatch;
    }
    if (earliest_desync()) {
        return SessionStatus::desync_detected;
    }
    return SessionStatus::converged;
}

SessionResult RollbackSession::run() {
    const std::uint64_t limit = frame_limit(settings_);
    while (frame_ < limit && status() == SessionStatus::running) {
        run_frame();
    }
    return result();
}

SessionResult RollbackSession::result() const {
    SessionResult result;
    result.status = status();
    result.frames = frame_;
    for (std::uint32_t index = 0; index < session_peer_count; ++index) {
        const RollbackPeer& peer = peers_[index];
        const PeerStats& stats = peer.stats();
        result.peers[index] = stats;
        result.final_hashes[index] = peer.current_hash();
        result.final_ticks[index] = peer.tick();
        result.rollbacks += stats.rollbacks;
        result.resimulated_ticks += stats.resimulated_ticks;
        result.max_resimulated = std::max(result.max_resimulated, stats.max_resimulated);
        result.stalls += stats.stalls;
        result.hash_checks += stats.hash_checks;
    }
    result.expected_hash_checks = session_peer_count * checkpoint_count(settings_);
    result.network = network_.stats();
    result.desync = earliest_desync();
    result.samples = samples_;
    return result;
}

std::vector<ResimulationSample> RollbackSession::resimulation_history() const {
    std::vector<ResimulationSample> ordered;
    ordered.reserve(history_.size());
    for (std::size_t offset = 0; offset < history_.size(); ++offset) {
        ordered.push_back(history_[(history_head_ + offset) % history_.size()]);
    }
    return ordered;
}

SessionView RollbackSession::view() const {
    SessionView view;
    view.conditions = network_.conditions();
    view.network = network_.stats();
    view.frame = frame_;
    view.target_ticks = settings_.ticks;
    view.input_delay = settings_.input_delay;
    view.rollback_window = settings_.rollback_window;
    for (std::uint32_t index = 0; index < session_peer_count; ++index) {
        view.peers[index] = peers_[index].view();
    }
    view.resimulation_history = resimulation_history();
    view.desync = earliest_desync();
    view.status = status();
    return view;
}

}
