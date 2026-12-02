#include "strata/net/rollback_peer.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>

#include "strata/core/assertion.h"
#include "strata/sim/fixed_step_loop.h"

namespace strata::net {
namespace {

sim::SceneState make_peer_state(const SessionSettings& settings, jobs::ThreadPool* pool) {
    sim::SceneState state;
    state.seed = settings.seed;
    state.threads = pool != nullptr ? pool->thread_count() : 1;
    state.pool = pool;
    const std::span<const double> parameters = settings.scene->player_inputs->session_parameters;
    state.parameters.assign(parameters.begin(), parameters.end());
    state.snapshots.capacity = settings.rollback_window + 1;
    state.snapshots.mode = settings.snapshot_mode;
    state.snapshots.every_tick = true;
    return state;
}

}

RollbackPeer::RollbackPeer(const SessionSettings& settings, std::uint32_t local_player, jobs::ThreadPool* pool)
    : settings_(settings),
      scene_(settings.scene),
      binding_(settings.scene->player_inputs),
      local_player_(local_player),
      remote_player_((local_player + 1) % session_peer_count),
      state_(make_peer_state(settings, pool)),
      queues_{InputQueue(settings.initial_commands[0]), InputQueue(settings.initial_commands[1])} {
    STRATA_ASSERT_MSG(binding_ != nullptr && binding_->player_count == session_peer_count,
                      "a rollback session needs a scene with a two-player input binding");
    sim::ensure_simulation(*scene_, state_);
    for (std::uint32_t player = 0; player < session_peer_count; ++player) {
        for (std::uint64_t tick = 0; tick < settings_.input_delay && tick < settings_.ticks; ++tick) {
            queues_[player].confirm(tick, settings_.initial_commands[player]);
        }
    }
    remote_has_inputs_until_ = std::min<std::uint64_t>(settings_.input_delay, settings_.ticks);
    record_checkpoint();
}

void RollbackPeer::begin_frame() noexcept {
    frame_resimulated_ = 0;
    frame_stalled_ = false;
}

void RollbackPeer::sample_local_input() {
    if (error_ != PeerError::none) {
        return;
    }
    const std::uint64_t target = tick() + settings_.input_delay;
    if (target >= settings_.ticks || queues_[local_player_].confirmed(target)) {
        return;
    }
    const std::uint64_t command = manual_command_ ? *manual_command_
                                                  : binding_->scripted_command(settings_.seed, local_player_, target,
                                                                               settings_.script);
    queues_[local_player_].confirm(target, command);
}

Packet RollbackPeer::build_packet() {
    Packet packet;
    packet.sender = local_player_;
    packet.sequence = next_sequence_++;
    packet.sender_tick = tick();
    packet.input_ack = queues_[remote_player_].frontier();
    const InputQueue& local = queues_[local_player_];
    const std::uint64_t first = remote_has_inputs_until_;
    const std::uint64_t end = std::min<std::uint64_t>(local.frontier(), first + settings_.max_inputs_per_packet);
    packet.first_tick = first;
    for (std::uint64_t input_tick = first; input_tick < end; ++input_tick) {
        packet.commands.push_back(*local.confirmed(input_tick));
    }
    packet.hash_ack = remote_report_frontier_;
    const std::size_t report_count = std::min<std::size_t>(unacked_reports_.size(), settings_.hash_reports_per_packet);
    packet.hashes.assign(unacked_reports_.begin(), unacked_reports_.begin() + static_cast<std::ptrdiff_t>(report_count));
    ++stats_.packets_sent;
    return packet;
}

void RollbackPeer::note_remote_command(std::uint64_t input_tick, std::uint64_t command) {
    if (input_tick >= settings_.ticks) {
        return;
    }
    if (settings_.corruption && settings_.corruption->peer == local_player_ && settings_.corruption->tick == input_tick) {
        command ^= settings_.corruption->mask;
    }
    if (!queues_[remote_player_].confirm(input_tick, command)) {
        return;
    }
    if (input_tick < tick() && simulated_remote_[static_cast<std::size_t>(input_tick)] != command) {
        pending_rollback_ = pending_rollback_ ? std::min(*pending_rollback_, input_tick) : input_tick;
    }
}

void RollbackPeer::receive(const Packet& packet) {
    ++stats_.packets_received;
    remote_has_inputs_until_ = std::max(remote_has_inputs_until_, packet.input_ack);
    for (std::size_t index = 0; index < packet.commands.size(); ++index) {
        note_remote_command(packet.first_tick + index, packet.commands[index]);
    }
    acknowledge_reports(packet.hash_ack);
    for (const HashReport& report : packet.hashes) {
        accept_remote_report(report);
    }
}

void RollbackPeer::acknowledge_reports(std::uint64_t remote_frontier) noexcept {
    while (!unacked_reports_.empty() && unacked_reports_.front().tick < remote_frontier) {
        unacked_reports_.pop_front();
    }
}

void RollbackPeer::accept_remote_report(const HashReport& report) {
    if (report.tick != remote_report_frontier_) {
        return;
    }
    remote_reports_.emplace(report.tick, report.hash);
    remote_report_frontier_ = next_checkpoint_after(report.tick);
    compare_reports(report.tick);
}

sim::InputFrame RollbackPeer::frame_for_tick(std::uint64_t frame_tick) {
    std::array<std::uint64_t, session_peer_count> commands{};
    const std::optional<std::uint64_t> local = queues_[local_player_].confirmed(frame_tick);
    STRATA_ASSERT_MSG(local.has_value(), "the local input of a simulated tick is always known");
    commands[local_player_] = *local;
    commands[remote_player_] = queues_[remote_player_].predict(frame_tick);
    const std::size_t index = static_cast<std::size_t>(frame_tick);
    if (simulated_remote_.size() <= index) {
        simulated_remote_.resize(index + 1, 0);
    }
    simulated_remote_[index] = commands[remote_player_];
    if (!queues_[remote_player_].confirmed(frame_tick)) {
        ++stats_.predicted_ticks;
    }
    return sim::player_input_frame(*binding_, frame_tick, commands);
}

void RollbackPeer::step_one(const sim::InputFrame& frame) {
    sim::resimulate_scene_to_tick(*scene_, state_, state_.tick + 1, std::span<const sim::InputFrame>(&frame, 1));
    record_checkpoint();
}

bool RollbackPeer::is_checkpoint(std::uint64_t checkpoint_tick) const noexcept {
    return checkpoint_tick % settings_.hash_interval == 0 || checkpoint_tick == settings_.ticks;
}

std::uint64_t RollbackPeer::next_checkpoint_after(std::uint64_t checkpoint_tick) const noexcept {
    const std::uint64_t next_multiple = (checkpoint_tick / settings_.hash_interval + 1) * settings_.hash_interval;
    return checkpoint_tick < settings_.ticks ? std::min(next_multiple, settings_.ticks) : next_multiple;
}

void RollbackPeer::record_checkpoint() {
    if (is_checkpoint(tick())) {
        checkpoint_hashes_[tick()] = state_.simulation->world().state_hash();
    }
}

void RollbackPeer::reconcile() {
    if (!pending_rollback_ || error_ != PeerError::none) {
        return;
    }
    const std::uint64_t target = *pending_rollback_;
    pending_rollback_.reset();
    const std::uint64_t present = tick();
    const ecs::SnapshotRing* ring = state_.simulation->snapshot_ring();
    const std::optional<std::uint64_t> oldest = ring != nullptr ? ring->oldest_tick() : std::nullopt;
    if (!oldest || target < *oldest || !sim::restore_scene_to_tick(state_, target)) {
        error_ = PeerError::rollback_window_exceeded;
        return;
    }
    for (std::uint64_t replay_tick = target; replay_tick < present; ++replay_tick) {
        step_one(frame_for_tick(replay_tick));
    }
    const std::uint64_t resimulated = present - target;
    ++stats_.rollbacks;
    stats_.resimulated_ticks += resimulated;
    stats_.max_resimulated = std::max(stats_.max_resimulated, resimulated);
    frame_resimulated_ += static_cast<std::uint32_t>(resimulated);
    publish_confirmed_hashes();
}

void RollbackPeer::advance() {
    if (error_ != PeerError::none || tick() >= settings_.ticks) {
        publish_confirmed_hashes();
        return;
    }
    const std::uint64_t frontier = queues_[remote_player_].frontier();
    const std::uint64_t depth_after_step = tick() + 1 > frontier ? tick() + 1 - frontier : 0;
    if (settings_.stall_at_window && depth_after_step > settings_.rollback_window) {
        ++stats_.stalls;
        frame_stalled_ = true;
        publish_confirmed_hashes();
        return;
    }
    step_one(frame_for_tick(tick()));
    publish_confirmed_hashes();
}

std::uint64_t RollbackPeer::confirmed_tick() const noexcept {
    if (error_ != PeerError::none || pending_rollback_) {
        return std::min(next_publish_tick_, tick());
    }
    return std::min({queues_[remote_player_].frontier(), queues_[local_player_].frontier(), tick()});
}

bool RollbackPeer::hash_exchange_complete() const noexcept {
    return !next_publish_valid_ && unacked_reports_.empty() && remote_report_frontier_ > settings_.ticks;
}

bool RollbackPeer::finished() const noexcept {
    return error_ == PeerError::none && !pending_rollback_ && tick() == settings_.ticks &&
           queues_[remote_player_].frontier() >= settings_.ticks && hash_exchange_complete();
}

void RollbackPeer::publish_confirmed_hashes() {
    if (error_ != PeerError::none || pending_rollback_) {
        return;
    }
    const std::uint64_t confirmed = confirmed_tick();
    while (next_publish_valid_ && next_publish_tick_ <= confirmed) {
        const auto found = checkpoint_hashes_.find(next_publish_tick_);
        STRATA_ASSERT_MSG(found != checkpoint_hashes_.end(), "every checkpoint tick has a recorded hash");
        const HashReport report{next_publish_tick_, found->second};
        unacked_reports_.push_back(report);
        last_published_ = report;
        own_reports_.emplace(report.tick, report.hash);
        compare_reports(report.tick);
        checkpoint_hashes_.erase(checkpoint_hashes_.begin(), std::next(found));
        if (next_publish_tick_ >= settings_.ticks) {
            next_publish_valid_ = false;
            break;
        }
        next_publish_tick_ = next_checkpoint_after(next_publish_tick_);
    }
}

void RollbackPeer::compare_reports(std::uint64_t report_tick) {
    const auto own = own_reports_.find(report_tick);
    const auto remote = remote_reports_.find(report_tick);
    if (own == own_reports_.end() || remote == remote_reports_.end()) {
        return;
    }
    ++stats_.hash_checks;
    if (own->second != remote->second && (!desync_ || report_tick < desync_->tick)) {
        desync_ = Desync{report_tick, own->second, remote->second, local_player_};
    }
    own_reports_.erase(own);
    remote_reports_.erase(remote);
}

std::uint64_t RollbackPeer::current_hash() const noexcept {
    return state_.simulation->world().state_hash();
}

PeerView RollbackPeer::view() const {
    PeerView view;
    view.player = local_player_;
    view.predicted_tick = tick();
    view.confirmed_tick = confirmed_tick();
    view.remote_frontier = remote_frontier();
    view.last_frame_resimulated = frame_resimulated_;
    view.stalled_last_frame = frame_stalled_;
    view.stats = stats_;
    view.last_confirmed_hash = last_confirmed_hash();
    view.current_hash = current_hash();
    view.desync = desync_;
    view.error = error_;
    return view;
}

}
