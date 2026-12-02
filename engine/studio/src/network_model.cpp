#include "network_model.h"

#include <algorithm>
#include <array>

#include "strata/core/math_functions.h"
#include "strata/jobs/pool_options.h"

namespace strata::studio {
namespace {

constexpr std::uint16_t eighth_turn = 8192;

constexpr std::array<std::uint16_t, 9> compass_aim = {
    static_cast<std::uint16_t>(5 * eighth_turn), static_cast<std::uint16_t>(6 * eighth_turn),
    static_cast<std::uint16_t>(7 * eighth_turn), static_cast<std::uint16_t>(4 * eighth_turn),
    0,
    0,
    static_cast<std::uint16_t>(3 * eighth_turn), static_cast<std::uint16_t>(2 * eighth_turn),
    static_cast<std::uint16_t>(1 * eighth_turn)};

std::int8_t axis_of(bool negative, bool positive) noexcept {
    return static_cast<std::int8_t>((positive ? 1 : 0) - (negative ? 1 : 0));
}

net::NetworkConditions clamped(const net::NetworkConditions& conditions) noexcept {
    net::NetworkConditions result = conditions;
    result.latency_ms = std::min(result.latency_ms, net::max_latency_ms);
    result.jitter_ms = std::min(result.jitter_ms, net::max_jitter_ms);
    result.loss = std::clamp(result.loss, 0.0, 1.0);
    result.reorder = std::clamp(result.reorder, 0.0, 1.0);
    return result;
}

}

sim::arena::Command command_from_keys(const KeyboardState& keys, std::uint16_t previous_aim) noexcept {
    sim::arena::Command command;
    command.move_x = axis_of(keys.left, keys.right);
    command.move_y = axis_of(keys.up, keys.down);
    command.aim = previous_aim;
    if (command.move_x != 0 || command.move_y != 0) {
        const std::size_t index = static_cast<std::size_t>((command.move_y + 1) * 3 + (command.move_x + 1));
        command.aim = compass_aim[index];
    }
    command.fire = keys.fire;
    return command;
}

const PresentedEntity* PeerPresentation::find(ecs::Entity entity) const noexcept {
    for (const PresentedEntity& candidate : entities) {
        if (candidate.entity == entity) {
            return &candidate;
        }
    }
    return nullptr;
}

PresentationUpdate update_presentation(PeerPresentation& presentation, sim::DrawList& collected, std::uint64_t tick,
                                       bool resimulated, ecs::Entity watched) {
    PresentationUpdate update;
    update.resimulated = resimulated;
    update.watched = watched;
    const bool had_previous_frame = presentation.valid;
    const std::uint64_t advanced = had_previous_frame && tick > presentation.tick ? tick - presentation.tick : 0;
    std::vector<PresentedEntity> next;
    next.reserve(presentation.entities.size() + 4);
    for (const sim::DrawItem& item : collected.items) {
        if (item.entity.is_null() || (!next.empty() && next.back().entity == item.entity)) {
            continue;
        }
        bool seen = false;
        for (const PresentedEntity& existing : next) {
            if (existing.entity == item.entity) {
                seen = true;
                break;
            }
        }
        if (seen) {
            continue;
        }
        PresentedEntity record;
        record.entity = item.entity;
        record.sim_x = item.x;
        record.sim_y = item.y;
        const PresentedEntity* old = had_previous_frame ? presentation.find(item.entity) : nullptr;
        if (old != nullptr) {
            const float raw_x = item.x - old->sim_x;
            const float raw_y = item.y - old->sim_y;
            const float travel = static_cast<float>(advanced);
            const float expected_x = old->sim_x + (old->has_step ? old->step_x * travel : 0.0F);
            const float expected_y = old->sim_y + (old->has_step ? old->step_y * travel : 0.0F);
            const float correction_x = resimulated ? expected_x - item.x : 0.0F;
            const float correction_y = resimulated ? expected_y - item.y : 0.0F;
            record.offset_x = (old->offset_x + correction_x) * correction_decay_per_frame;
            record.offset_y = (old->offset_y + correction_y) * correction_decay_per_frame;
            record.previous_x = old->shown_x;
            record.previous_y = old->shown_y;
            record.has_previous = true;
            if (resimulated) {
                record.has_step = false;
            } else if (advanced == 1) {
                record.step_x = raw_x;
                record.step_y = raw_y;
                record.has_step = true;
            } else {
                record.step_x = old->step_x;
                record.step_y = old->step_y;
                record.has_step = old->has_step;
            }
            const float offset_squared = record.offset_x * record.offset_x + record.offset_y * record.offset_y;
            const float step_squared = raw_x * raw_x + raw_y * raw_y;
            const bool teleported = !resimulated && step_squared > teleport_step_distance * teleport_step_distance;
            if (teleported || offset_squared > correction_snap_distance * correction_snap_distance) {
                record.offset_x = 0.0F;
                record.offset_y = 0.0F;
                record.has_previous = false;
                record.has_step = false;
            }
            if (item.entity == watched) {
                update.watched_seen = true;
                update.watched_expected_x = expected_x;
                update.watched_expected_y = expected_y;
                update.watched_correction = core::math::sqrt(correction_x * correction_x + correction_y * correction_y);
            }
        }
        record.shown_x = record.sim_x + record.offset_x;
        record.shown_y = record.sim_y + record.offset_y;
        next.push_back(record);
    }
    presentation.entities.swap(next);
    presentation.list.items.swap(collected.items);
    presentation.list.static_count = collected.static_count;
    presentation.list.fixed_count = collected.fixed_count;
    presentation.list.static_revision = collected.static_revision;
    presentation.tick = tick;
    presentation.valid = true;
    return update;
}

void present_at(const PeerPresentation& presentation, float alpha, float offset_x, float offset_y, sim::DrawList& out) {
    const float blend = std::clamp(alpha, 0.0F, 1.0F);
    ecs::Entity cached_entity = ecs::null_entity;
    float shift_x = 0.0F;
    float shift_y = 0.0F;
    for (const sim::DrawItem& item : presentation.list.items) {
        sim::DrawItem moved = item;
        if (!item.entity.is_null()) {
            if (item.entity != cached_entity) {
                cached_entity = item.entity;
                shift_x = 0.0F;
                shift_y = 0.0F;
                if (const PresentedEntity* record = presentation.find(item.entity); record != nullptr) {
                    float drawn_x = record->shown_x;
                    float drawn_y = record->shown_y;
                    if (record->has_previous) {
                        drawn_x = record->previous_x + (record->shown_x - record->previous_x) * blend;
                        drawn_y = record->previous_y + (record->shown_y - record->previous_y) * blend;
                    }
                    shift_x = drawn_x - record->sim_x;
                    shift_y = drawn_y - record->sim_y;
                }
            }
            moved.x += shift_x;
            moved.y += shift_y;
        }
        moved.x += offset_x;
        moved.y += offset_y;
        out.items.push_back(moved);
    }
}

NetworkReadout readout_of(const net::SessionView& view) {
    NetworkReadout readout;
    readout.active = true;
    readout.status = view.status;
    readout.frame = view.frame;
    readout.conditions = view.conditions;
    readout.network = view.network;
    readout.peers = view.peers;
    for (const net::PeerView& peer : view.peers) {
        readout.rollbacks += peer.stats.rollbacks;
        readout.resimulated_ticks += peer.stats.resimulated_ticks;
        readout.max_resimulated = std::max(readout.max_resimulated, peer.stats.max_resimulated);
        readout.stalls += peer.stats.stalls;
    }
    readout.mean_resimulated =
        readout.rollbacks == 0 ? 0.0
                               : static_cast<double>(readout.resimulated_ticks) / static_cast<double>(readout.rollbacks);
    readout.desync = view.desync;
    readout.resimulation_history = view.resimulation_history;
    return readout;
}

std::expected<void, std::string> NetworkModel::start(const sim::SceneCatalog& catalog, std::uint32_t threads,
                                                     std::string_view scene_name) {
    stop();
    const sim::SceneDefinition* scene = catalog.find(scene_name);
    if (scene == nullptr) {
        return std::unexpected("the scene '" + std::string(scene_name) + "' is not registered");
    }
    jobs::PoolOptions options;
    options.thread_count = std::max<std::uint32_t>(threads, 1);
    options.record_timing = false;
    pool_ = std::make_unique<jobs::ThreadPool>(options);
    net::SessionSettings settings;
    settings.scene = scene;
    settings.seed = draft.seed;
    settings.ticks = network_session_ticks;
    settings.hash_interval = std::max<std::uint32_t>(draft.hash_interval, 1);
    settings.conditions = clamped(draft.conditions);
    if (draft.corrupt_peer_two) {
        settings.corruption = net::InputCorruption{1, draft.corrupt_tick, 0x80};
    }
    auto created = net::RollbackSession::create(settings, pool_.get());
    if (!created) {
        pool_.reset();
        return std::unexpected(created.error());
    }
    session_ = std::move(*created);
    rollback_series_.clear();
    last_aim_ = 0;
    hook_command_.reset();
    second_hook_command_.reset();
    presentations_ = {};
    marks_.clear();
    present_peers(false);
    return {};
}

void NetworkModel::stop() noexcept {
    session_.reset();
    pool_.reset();
    rollback_series_.clear();
    marks_.clear();
    presentations_ = {};
}

void NetworkModel::push_rollback_total() {
    std::uint64_t total = 0;
    for (std::uint32_t index = 0; index < net::session_peer_count; ++index) {
        total += session_->peer(index).stats().rollbacks;
    }
    if (rollback_series_.size() == network_series_capacity) {
        rollback_series_.erase(rollback_series_.begin());
    }
    rollback_series_.push_back(static_cast<float>(total));
}

void NetworkModel::apply_manual_commands() {
    if (hook_command_) {
        session_->set_manual_command(0, *hook_command_);
    } else if (draft.input == LocalInput::keyboard) {
        const sim::arena::Command command = command_from_keys(keys_, last_aim_);
        last_aim_ = command.aim;
        session_->set_manual_command(0, sim::arena::encode_command(command));
    } else {
        session_->set_manual_command(0, std::nullopt);
    }
    if (second_hook_command_ && draft.second_player_keys) {
        session_->set_manual_command(1, *second_hook_command_);
    } else {
        session_->set_manual_command(1, std::nullopt);
    }
}

void NetworkModel::present_peers(bool after_frame) {
    const sim::SceneDefinition& scene = *session_->settings().scene;
    const std::uint64_t frame = session_->frame();
    for (std::uint32_t peer = 0; peer < net::session_peer_count; ++peer) {
        const net::RollbackPeer& state = session_->peer(peer);
        scratch_list_.clear();
        sim::collect_scene_draw_list(scene, state.scene_state(), scratch_list_);
        const bool resimulated = after_frame && state.last_frame_resimulated() > 0;
        const ecs::Entity remote = player_entity_ != nullptr ? player_entity_(state.remote_player()) : ecs::null_entity;
        const PresentationUpdate update =
            update_presentation(presentations_[peer], scratch_list_, state.tick(), resimulated, remote);
        if (!resimulated) {
            continue;
        }
        RollbackMark mark;
        mark.peer = peer;
        mark.frame = frame;
        mark.depth = state.last_frame_resimulated();
        mark.has_ghost = update.watched_seen;
        mark.ghost_x = update.watched_expected_x;
        mark.ghost_y = update.watched_expected_y;
        mark.correction = update.watched_correction;
        if (marks_.size() == rollback_mark_capacity) {
            marks_.erase(marks_.begin());
        }
        marks_.push_back(mark);
    }
    while (!marks_.empty() && frame - marks_.front().frame > rollback_mark_lifetime_frames) {
        marks_.erase(marks_.begin());
    }
}

void NetworkModel::step() {
    if (!session_ || session_->status() != net::SessionStatus::running) {
        return;
    }
    if (!presentations_[0].valid) {
        present_peers(false);
    }
    apply_manual_commands();
    session_->run_frame();
    present_peers(true);
    push_rollback_total();
}

void NetworkModel::set_conditions(const net::NetworkConditions& conditions) noexcept {
    draft.conditions = clamped(conditions);
    if (session_) {
        session_->set_conditions(draft.conditions);
    }
}

void NetworkModel::set_keyboard(const KeyboardState& keys) noexcept {
    keys_ = keys;
}

NetworkReadout NetworkModel::readout() const {
    if (!session_) {
        return NetworkReadout{};
    }
    return readout_of(session_->view());
}

}
