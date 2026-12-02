#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "strata/ecs/entity.h"
#include "strata/net/network_conditions.h"
#include "strata/net/session_types.h"
#include "strata/render/camera.h"
#include "strata/render/debug_overlay.h"
#include "strata/sim/input_frame.h"
#include "strata/sim/scene.h"

namespace strata::studio {

struct ScreenRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

enum class HookKey : std::uint8_t {
    left,
    right,
    up,
    down,
    space,
    w,
    a,
    s,
    d,
    q,
    e,
    f,
    r,
    x,
    z,
    c,
    h,
    i,
    j,
    k,
    l,
    u,
    o,
    g,
    t,
    n,
    b,
    v,
    one,
    two,
    three,
    four,
    count
};

inline constexpr std::size_t hook_key_count = static_cast<std::size_t>(HookKey::count);

enum class HookButton : std::uint8_t { primary, secondary, middle, count };

inline constexpr std::size_t hook_button_count = static_cast<std::size_t>(HookButton::count);

struct ViewportInput {
    bool hovered = false;
    bool focused = false;
    bool play_mode = false;
    bool modifier_down = false;
    float world_x = 0.0F;
    float world_y = 0.0F;
    float wheel = 0.0F;
    std::uint64_t tick = 0;
    std::array<bool, hook_button_count> button_down{};
    std::array<bool, hook_button_count> button_pressed{};
    std::array<bool, hook_button_count> button_released{};
    std::array<bool, hook_key_count> key_down{};
    std::array<bool, hook_key_count> key_pressed{};
    std::array<float, hook_button_count> press_world_x{};
    std::array<float, hook_button_count> press_world_y{};
    std::array<bool, hook_button_count> button_dragged{};
    std::uint32_t hud_flags = 0;

    bool down(HookButton button) const noexcept { return button_down[static_cast<std::size_t>(button)]; }
    bool pressed(HookButton button) const noexcept { return button_pressed[static_cast<std::size_t>(button)]; }
    bool released(HookButton button) const noexcept { return button_released[static_cast<std::size_t>(button)]; }
    bool dragged(HookButton button) const noexcept { return button_dragged[static_cast<std::size_t>(button)]; }
    bool down(HookKey key) const noexcept { return key_down[static_cast<std::size_t>(key)]; }
    bool pressed(HookKey key) const noexcept { return key_pressed[static_cast<std::size_t>(key)]; }
};

enum class MonitorState : std::uint8_t { off, waiting, catching_up, in_sync, diverged };

struct MonitorReadout {
    MonitorState state = MonitorState::off;
    std::uint32_t shadow_threads = 0;
    std::uint64_t shadow_tick = 0;
    std::uint64_t compared_ticks = 0;
    std::uint64_t matching_ticks = 0;
    std::uint64_t first_diverging_tick = 0;
    bool has_hashes = false;
    std::uint64_t live_hash = 0;
    std::uint64_t shadow_hash = 0;
};

struct HistoryReadout {
    bool enabled = false;
    bool has_ring = false;
    bool playing = false;
    bool rewound = false;
    std::uint32_t capacity = 0;
    std::uint32_t occupancy = 0;
    std::uint64_t tick = 0;
    std::uint64_t ring_oldest = 0;
    std::uint64_t ring_newest = 0;
    std::uint64_t high_water = 0;
    std::uint64_t live_bytes = 0;
    std::uint64_t reserved_bytes = 0;
};

struct FrameReadout {
    std::size_t samples = 0;
    double frame_ms_mean = 0.0;
    double frame_ms_p95 = 0.0;
    bool has_render_times = false;
    bool synthetic = false;
    double extract_ms = 0.0;
    double build_ms = 0.0;
    double submit_ms = 0.0;
    std::string_view backend = "vertex arrays";
};

struct SnapshotReadout {
    bool available = false;
    double dirty_chunk_ratio = 0.0;
    std::uint64_t slot_bytes = 0;
    std::uint64_t copied_bytes = 0;
};

struct HudReadout {
    std::uint32_t threads = 1;
    std::size_t tick_samples = 0;
    double tick_ms_mean = 0.0;
    double tick_ms_p95 = 0.0;
    MonitorReadout monitor;
    HistoryReadout history;
    FrameReadout frame;
    SnapshotReadout snapshot;
    std::size_t entities = 0;
    bool has_state_hash = false;
    std::uint64_t state_hash = 0;
    bool editor_playing = false;
};

inline constexpr std::size_t session_strip_length = 90;
inline constexpr std::uint64_t no_rollback_yet = ~0ULL;
inline constexpr std::uint64_t keep_scripted_command = ~0ULL;

struct SessionHudPeer {
    std::uint32_t player = 0;
    std::uint64_t predicted_tick = 0;
    std::uint64_t confirmed_tick = 0;
    std::uint64_t rollbacks = 0;
    std::uint64_t resimulated_ticks = 0;
    std::uint64_t max_resimulated = 0;
    std::uint64_t stalls = 0;
    std::uint64_t hash = 0;
    std::uint64_t frames_since_rollback = no_rollback_yet;
    std::uint32_t last_depth = 0;
    bool stalled = false;
};

struct SessionHud {
    bool active = false;
    net::NetworkConditions conditions;
    std::uint64_t frame = 0;
    net::SessionStatus status = net::SessionStatus::running;
    bool desync = false;
    std::uint64_t desync_tick = 0;
    std::uint64_t hash_checks = 0;
    std::array<SessionHudPeer, net::session_peer_count> peers;
    std::uint64_t rollbacks = 0;
    std::uint64_t resimulated_ticks = 0;
    std::uint64_t max_resimulated = 0;
    std::uint64_t stalls = 0;
    double mean_resimulated = 0.0;
    std::uint32_t strip_count = 0;
    std::array<std::array<std::uint8_t, session_strip_length>, net::session_peer_count> strip{};
    bool second_player_keys = false;
    std::array<bool, net::session_peer_count> keyboard_driven{};
    std::uint32_t max_latency_ms = 0;
    std::uint32_t max_jitter_ms = 0;
    double max_loss = 0.0;
    std::array<float, net::session_peer_count> view_x{};
    std::array<float, net::session_peer_count> view_y{};
    float view_width = 0.0F;
    float view_height = 0.0F;
};

struct SessionHudRequests {
    std::optional<net::NetworkConditions> conditions;
    std::optional<bool> second_player_keys;
    bool restart = false;
};

struct HudCamera {
    render::Camera camera;
    unsigned target_width = 1;
    unsigned target_height = 1;
};

struct ScreenPoint {
    float x = 0.0F;
    float y = 0.0F;
};

struct HudRegion {
    std::string_view id;
    ScreenRect rect;
    bool enabled = true;
};

struct HudOutput {
    std::vector<sim::ComponentEdit> edits;
    std::optional<std::uint32_t> hud_flags;
    std::optional<std::uint32_t> restart_entities;
    std::vector<HudRegion> regions;

    void clear() {
        edits.clear();
        hud_flags.reset();
        restart_entities.reset();
        regions.clear();
    }

    const HudRegion* find(std::string_view id) const noexcept {
        for (const HudRegion& region : regions) {
            if (region.id == id) {
                return &region;
            }
        }
        return nullptr;
    }
};

struct HudContext {
    const sim::SceneDefinition* scene = nullptr;
    const sim::SceneState* state = nullptr;
    ScreenRect viewport;
    bool play_mode = false;
    HudReadout readout;
    HudCamera camera;
    const SessionHud* session = nullptr;
    SessionHudRequests* requests = nullptr;
    std::uint32_t hud_flags = 0;
    const ViewportInput* input = nullptr;
    HudOutput* output = nullptr;
};

struct OverlayContext {
    const sim::SceneDefinition* scene = nullptr;
    const sim::SceneState* state = nullptr;
    HudCamera camera;
    std::uint32_t hud_flags = 0;
    const ViewportInput* input = nullptr;
};

struct HookBinding {
    std::string_view key;
    std::string_view action;
};

inline ScreenPoint world_to_screen(const HudContext& context, float world_x, float world_y) noexcept {
    const render::Point2 pixel = render::world_to_pixel(context.camera.camera, render::Point2{world_x, world_y},
                                                        context.camera.target_width, context.camera.target_height);
    const float scale_x = context.viewport.width / static_cast<float>(context.camera.target_width);
    const float scale_y = context.viewport.height / static_cast<float>(context.camera.target_height);
    return ScreenPoint{context.viewport.x + pixel.x * scale_x, context.viewport.y + pixel.y * scale_y};
}

using HudDrawFunction = void (*)(const HudContext& context);
using InputEditFunction = void (*)(const ViewportInput& input, const sim::SceneState& state,
                                   std::vector<sim::ComponentEdit>& edits);
using PlayerCommandFunction = std::uint64_t (*)(const ViewportInput& input, std::uint64_t previous_command);
using HudFlagsFunction = std::uint32_t (*)(const ViewportInput& input, std::uint32_t flags);
using OverlayFunction = void (*)(const OverlayContext& context, render::DebugOverlay& overlay);
using PressClaimFunction = bool (*)(const sim::SceneState& state, float world_x, float world_y);
using HudStateFlagsFunction = std::uint32_t (*)(const ViewportInput& input, const sim::SceneState& state,
                                                std::uint32_t flags);

constexpr bool primary_drag_pans_camera(bool scene_claims_button, bool scene_decides_per_press,
                                        bool scene_claimed_press) noexcept {
    return !scene_claims_button || (scene_decides_per_press && !scene_claimed_press);
}

struct SceneHooks {
    std::string_view scene;
    HudDrawFunction draw_hud = nullptr;
    InputEditFunction map_input = nullptr;
    PlayerCommandFunction map_player_command = nullptr;
    bool claims_primary_button = false;
    bool hides_camera_readout = false;
    std::uint32_t history_depth = 0;
    bool history_keys = false;
    bool starts_session = false;
    bool two_peer_view = false;
    ecs::Entity (*player_entity)(std::uint32_t player) = nullptr;
    PlayerCommandFunction map_second_player_command = nullptr;
    bool resume_after_scrub = false;
    std::span<const HookBinding> bindings{};
    std::uint32_t default_hud_flags = 0;
    HudFlagsFunction map_hud_flags = nullptr;
    OverlayFunction draw_overlay = nullptr;
    PressClaimFunction claims_primary_press = nullptr;
    HudStateFlagsFunction map_state_flags = nullptr;
    bool discard_future_after_scrub = false;
    bool hides_world_grid = false;
    std::uint32_t history_entity_limit = 0;
};

const SceneHooks* find_scene_hooks(std::span<const SceneHooks> hooks, std::string_view scene) noexcept;

}
