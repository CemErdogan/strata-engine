#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "strata/ecs/snapshot_ring.h"
#include "strata/net/network_conditions.h"
#include "strata/sim/player_input.h"
#include "strata/sim/scene.h"

namespace strata::net {

inline constexpr std::uint32_t session_peer_count = 2;
inline constexpr std::uint32_t max_rollback_window = 240;

struct InputCorruption {
    std::uint32_t peer = 1;
    std::uint64_t tick = 0;
    std::uint64_t mask = 0x80;
};

struct SessionSettings {
    const sim::SceneDefinition* scene = nullptr;
    std::uint64_t seed = 1;
    std::uint64_t ticks = 600;
    std::uint32_t input_delay = 2;
    std::uint32_t rollback_window = 16;
    std::uint32_t hash_interval = 10;
    std::uint32_t max_inputs_per_packet = 64;
    std::uint32_t hash_reports_per_packet = 64;
    std::uint64_t max_frames = 0;
    bool stall_at_window = true;
    bool record_frames = false;
    sim::InputScript script = sim::InputScript::varied;
    std::array<std::uint64_t, session_peer_count> initial_commands{};
    NetworkConditions conditions;
    ecs::SnapshotMode snapshot_mode = ecs::SnapshotMode::dirty;
    std::optional<InputCorruption> corruption;
};

std::uint64_t frame_limit(const SessionSettings& settings) noexcept;
std::uint64_t checkpoint_count(const SessionSettings& settings) noexcept;
std::uint64_t network_seed(std::uint64_t session_seed) noexcept;

}
