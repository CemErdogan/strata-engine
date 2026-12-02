#include "session_view.h"

#include <algorithm>
#include <array>

#include "strata/core/math_functions.h"
#include "strata/net/rollback_session.h"
#include "strata/sim/palette.h"

namespace strata::studio {
namespace {

constexpr float ghost_ring_grow = 1.4F;
constexpr float ghost_ring_band = 1.0F;
constexpr float minimum_ghost_distance = 1.5F;
constexpr sim::Color8 rollback_color = sim::palette::alert;

const sim::DrawItem* find_item(const sim::DrawList& list, ecs::Entity entity) noexcept {
    for (const sim::DrawItem& item : list.items) {
        if (item.entity == entity) {
            return &item;
        }
    }
    return nullptr;
}

void append_ghost(const RollbackMark& mark, std::uint64_t frame, const sim::DrawItem& remote, float offset_x,
                  float offset_y, sim::DrawList& out) {
    const std::uint64_t age = frame - mark.frame;
    if (!mark.has_ghost || mark.correction < minimum_ghost_distance || age >= ghost_lifetime_frames) {
        return;
    }
    const float ghost_x = offset_x + mark.ghost_x;
    const float ghost_y = offset_y + mark.ghost_y;
    out.items.push_back(
        sim::ring_item(ghost_x, ghost_y, remote.half_size * ghost_ring_grow, ghost_ring_band, rollback_color));
}

void append_ghosts(const NetworkModel& network, std::uint32_t peer, float offset_x, float offset_y, sim::DrawList& out) {
    const net::RollbackSession* session = network.session();
    if (session == nullptr || network.player_entity() == nullptr) {
        return;
    }
    const std::uint64_t frame = session->frame();
    const ecs::Entity remote_entity = network.player_entity()(session->peer(peer).remote_player());
    const sim::DrawItem* remote = find_item(network.presentation(peer).list, remote_entity);
    if (remote == nullptr) {
        return;
    }
    for (const RollbackMark& mark : network.marks()) {
        if (mark.peer == peer) {
            append_ghost(mark, frame, *remote, offset_x, offset_y, out);
        }
    }
}

}

TwoViewLayout two_view_layout(const sim::WorldExtent& scene_extent) noexcept {
    TwoViewLayout layout;
    layout.view_width = scene_extent.width;
    layout.view_height = scene_extent.height;
    layout.gap = scene_extent.width * two_view_gap_fraction;
    layout.top_margin = scene_extent.height * two_view_top_fraction;
    layout.bottom_margin = scene_extent.height * two_view_bottom_fraction;
    return layout;
}

sim::WorldExtent two_view_extent(const TwoViewLayout& layout) noexcept {
    return sim::WorldExtent{layout.total_width(), layout.total_height()};
}

void compose_two_peer_list(const NetworkModel& network, const TwoViewLayout& layout, float alpha, sim::DrawList& out) {
    out.clear();
    if (network.session() == nullptr) {
        return;
    }
    for (std::uint32_t peer = 0; peer < net::session_peer_count; ++peer) {
        present_at(network.presentation(peer), alpha, layout.origin_x(peer), layout.origin_y(), out);
        append_ghosts(network, peer, layout.origin_x(peer), layout.origin_y(), out);
    }
}

void compose_local_peer_list(const NetworkModel& network, float alpha, sim::DrawList& out) {
    out.clear();
    if (network.session() == nullptr) {
        return;
    }
    const PeerPresentation& presentation = network.presentation(0);
    present_at(presentation, alpha, 0.0F, 0.0F, out);
    out.static_count = std::min(presentation.list.static_count, out.items.size());
    out.fixed_count = std::min(presentation.list.fixed_count, out.items.size());
    out.static_revision = presentation.list.static_revision;
    append_ghosts(network, 0, 0.0F, 0.0F, out);
}

SessionHud build_session_hud(const NetworkModel& network, const TwoViewLayout& layout) {
    SessionHud hud;
    const net::RollbackSession* session = network.session();
    if (session == nullptr) {
        return hud;
    }
    const NetworkReadout readout = network.readout();
    hud.active = true;
    hud.conditions = readout.conditions;
    hud.frame = readout.frame;
    hud.status = readout.status;
    hud.desync = readout.desync.has_value();
    hud.desync_tick = readout.desync ? readout.desync->tick : 0;
    hud.rollbacks = readout.rollbacks;
    hud.resimulated_ticks = readout.resimulated_ticks;
    hud.max_resimulated = readout.max_resimulated;
    hud.stalls = readout.stalls;
    hud.mean_resimulated = readout.mean_resimulated;
    for (std::uint32_t peer = 0; peer < net::session_peer_count; ++peer) {
        const net::PeerView& view = readout.peers[peer];
        SessionHudPeer& target = hud.peers[peer];
        target.player = view.player;
        target.predicted_tick = view.predicted_tick;
        target.confirmed_tick = view.confirmed_tick;
        target.rollbacks = view.stats.rollbacks;
        target.resimulated_ticks = view.stats.resimulated_ticks;
        target.max_resimulated = view.stats.max_resimulated;
        target.stalls = view.stats.stalls;
        target.hash = view.current_hash;
        target.stalled = view.stalled_last_frame;
        hud.hash_checks = peer == 0 ? view.stats.hash_checks : std::min(hud.hash_checks, view.stats.hash_checks);
        hud.view_x[peer] = layout.origin_x(peer);
        hud.view_y[peer] = layout.origin_y();
    }
    hud.view_width = layout.view_width;
    hud.view_height = layout.view_height;
    for (const RollbackMark& mark : network.marks()) {
        SessionHudPeer& target = hud.peers[mark.peer];
        const std::uint64_t age = readout.frame - mark.frame;
        if (age < target.frames_since_rollback) {
            target.frames_since_rollback = age;
            target.last_depth = mark.depth;
        }
    }
    const std::vector<net::ResimulationSample>& history = readout.resimulation_history;
    const std::size_t count = std::min(history.size(), session_strip_length);
    hud.strip_count = static_cast<std::uint32_t>(count);
    for (std::size_t index = 0; index < count; ++index) {
        const net::ResimulationSample& sample = history[history.size() - count + index];
        for (std::uint32_t peer = 0; peer < net::session_peer_count; ++peer) {
            hud.strip[peer][index] = static_cast<std::uint8_t>(std::min<std::uint32_t>(sample.resimulated[peer], 255U));
        }
    }
    hud.second_player_keys = network.draft.second_player_keys;
    hud.keyboard_driven[0] = network.hook_command().has_value() || network.draft.input == LocalInput::keyboard;
    hud.keyboard_driven[1] = network.second_hook_command().has_value() && network.draft.second_player_keys;
    hud.max_latency_ms = slider_max_latency_ms;
    hud.max_jitter_ms = slider_max_jitter_ms;
    hud.max_loss = slider_max_loss;
    return hud;
}

}
