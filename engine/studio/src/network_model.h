#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "strata/jobs/thread_pool.h"
#include "strata/net/rollback_session.h"
#include "strata/ecs/entity.h"
#include "strata/sim/arena_scene.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/scene_catalog.h"

namespace strata::studio {

inline constexpr std::uint64_t network_session_ticks = 1'000'000;
inline constexpr std::size_t network_series_capacity = 600;
inline constexpr std::uint32_t slider_max_latency_ms = 500;
inline constexpr std::uint32_t slider_max_jitter_ms = 200;
inline constexpr double slider_max_loss = 0.5;
inline constexpr const char* network_scene_name = "arena";

enum class LocalInput : std::uint8_t { scripted, keyboard };

struct KeyboardState {
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;
    bool fire = false;

    friend bool operator==(const KeyboardState&, const KeyboardState&) = default;
};

sim::arena::Command command_from_keys(const KeyboardState& keys, std::uint16_t previous_aim) noexcept;

struct NetworkDraft {
    std::uint64_t seed = 1;
    net::NetworkConditions conditions{100, 20, 0.02, 1.0};
    LocalInput input = LocalInput::scripted;
    bool corrupt_peer_two = false;
    std::uint64_t corrupt_tick = 240;
    std::uint32_t hash_interval = 10;
    bool second_player_keys = false;
};

inline constexpr std::size_t rollback_mark_capacity = 12;
inline constexpr std::uint64_t rollback_mark_lifetime_frames = 48;
inline constexpr float correction_decay_per_frame = 0.85F;
inline constexpr float correction_snap_distance = 96.0F;
inline constexpr float teleport_step_distance = 20.0F;

struct RollbackMark {
    std::uint32_t peer = 0;
    std::uint64_t frame = 0;
    std::uint32_t depth = 0;
    float ghost_x = 0.0F;
    float ghost_y = 0.0F;
    float correction = 0.0F;
    bool has_ghost = false;
};

struct PresentedEntity {
    ecs::Entity entity;
    float sim_x = 0.0F;
    float sim_y = 0.0F;
    float step_x = 0.0F;
    float step_y = 0.0F;
    float offset_x = 0.0F;
    float offset_y = 0.0F;
    float shown_x = 0.0F;
    float shown_y = 0.0F;
    float previous_x = 0.0F;
    float previous_y = 0.0F;
    bool has_step = false;
    bool has_previous = false;
};

struct PeerPresentation {
    sim::DrawList list;
    std::vector<PresentedEntity> entities;
    std::uint64_t tick = 0;
    bool valid = false;

    const PresentedEntity* find(ecs::Entity entity) const noexcept;
};

struct PresentationUpdate {
    bool resimulated = false;
    ecs::Entity watched;
    bool watched_seen = false;
    float watched_expected_x = 0.0F;
    float watched_expected_y = 0.0F;
    float watched_correction = 0.0F;
};

PresentationUpdate update_presentation(PeerPresentation& presentation, sim::DrawList& collected, std::uint64_t tick,
                                       bool resimulated, ecs::Entity watched);
void present_at(const PeerPresentation& presentation, float alpha, float offset_x, float offset_y, sim::DrawList& out);

using PlayerEntityFunction = ecs::Entity (*)(std::uint32_t player);

struct NetworkReadout {
    bool active = false;
    net::SessionStatus status = net::SessionStatus::running;
    std::uint64_t frame = 0;
    net::NetworkConditions conditions;
    net::NetworkStats network;
    std::array<net::PeerView, net::session_peer_count> peers;
    std::uint64_t rollbacks = 0;
    std::uint64_t resimulated_ticks = 0;
    std::uint64_t max_resimulated = 0;
    std::uint64_t stalls = 0;
    double mean_resimulated = 0.0;
    std::optional<net::Desync> desync;
    std::vector<net::ResimulationSample> resimulation_history;
};

NetworkReadout readout_of(const net::SessionView& view);

class NetworkModel {
public:
    NetworkDraft draft;

    bool active() const noexcept { return session_ != nullptr; }
    std::expected<void, std::string> start(const sim::SceneCatalog& catalog, std::uint32_t threads,
                                           std::string_view scene_name = network_scene_name);
    void stop() noexcept;
    void step();
    void set_conditions(const net::NetworkConditions& conditions) noexcept;
    void set_keyboard(const KeyboardState& keys) noexcept;
    void set_hook_command(std::optional<std::uint64_t> command) noexcept { hook_command_ = command; }
    std::optional<std::uint64_t> hook_command() const noexcept { return hook_command_; }
    void set_second_hook_command(std::optional<std::uint64_t> command) noexcept { second_hook_command_ = command; }
    std::optional<std::uint64_t> second_hook_command() const noexcept { return second_hook_command_; }
    void set_player_entity(PlayerEntityFunction function) noexcept { player_entity_ = function; }
    const std::vector<RollbackMark>& marks() const noexcept { return marks_; }
    PlayerEntityFunction player_entity() const noexcept { return player_entity_; }
    const PeerPresentation& presentation(std::uint32_t peer) const noexcept { return presentations_[peer]; }

    NetworkReadout readout() const;
    const net::RollbackSession* session() const noexcept { return session_.get(); }
    const std::vector<float>& rollback_series() const noexcept { return rollback_series_; }
    const KeyboardState& keyboard() const noexcept { return keys_; }

private:
    void push_rollback_total();
    void apply_manual_commands();
    void present_peers(bool after_frame);

    std::unique_ptr<jobs::ThreadPool> pool_;
    std::unique_ptr<net::RollbackSession> session_;
    std::vector<float> rollback_series_;
    KeyboardState keys_;
    std::uint16_t last_aim_ = 0;
    std::optional<std::uint64_t> hook_command_;
    std::optional<std::uint64_t> second_hook_command_;
    PlayerEntityFunction player_entity_ = nullptr;
    std::array<PeerPresentation, net::session_peer_count> presentations_{};
    std::vector<RollbackMark> marks_;
    sim::DrawList scratch_list_;
};

}
