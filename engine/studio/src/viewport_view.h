#pragma once

#include <array>
#include <memory>
#include <optional>

#include "strata/ecs/entity.h"
#include "strata/render/camera.h"
#include "strata/render/frame_target.h"
#include "strata/render/interpolation.h"
#include "strata/render/scene_renderer.h"
#include "strata/sim/draw_list.h"
#include "strata/sim/scene.h"
#include "strata/studio/scene_hooks.h"
#include "viewport_pick.h"

namespace strata::studio {

struct PickResult {
    ecs::Entity entity;
};

struct ViewportTiming {
    double extract_ms = 0.0;
    double build_ms = 0.0;
    double submit_ms = 0.0;
};

struct ViewportFrame {
    const sim::DrawList& current;
    const sim::DrawList* previous = nullptr;
    float alpha = 1.0F;
};

class ViewportView {
public:
    ViewportTiming render_scene(const sim::SceneDefinition& scene, const sim::WorldExtent& extent,
                                const ViewportFrame& frame, std::optional<ecs::Entity> selected,
                                const render::DebugOverlay* overlay = nullptr);
    void prepare_view(const sim::SceneDefinition& scene, const sim::WorldExtent& extent);
    void draw_panel(bool* open);
    void draw_full_window();
    const render::Camera& camera() const noexcept { return camera_; }
    void set_camera(const render::Camera& camera) noexcept;
    void reset_camera() noexcept { user_moved_camera_ = false; }
    std::optional<PickResult> take_pick() noexcept;
    void set_scene_context(const SceneHooks* hooks, const sim::SceneDefinition* scene, const sim::SceneState* state,
                           bool play_mode) noexcept;
    void set_hud_readout(const HudReadout& readout) noexcept { readout_ = readout; }
    void set_hud_flags(std::uint32_t flags) noexcept { hud_flags_ = flags; }
    HudCamera drawn_view() const noexcept;
    void set_session_hud(const SessionHud* session, SessionHudRequests* requests) noexcept {
        session_ = session;
        requests_ = requests;
    }
    const ViewportInput* hook_input() const noexcept { return input_valid_ ? &input_ : nullptr; }
    const HudOutput& hud_output() const noexcept { return hud_output_; }

private:
    void draw_content(bool full_window);
    void apply_camera_input(const ViewportMapping& mapping, bool primary_pans);
    bool scene_claims_press(const ViewportMapping& mapping) const;
    void collect_hook_input(const ViewportMapping& mapping, bool hovered);
    void draw_hud(const ViewportMapping& mapping);
    bool hud_active() const noexcept;
    void update_pick(const ViewportMapping& mapping);

    std::unique_ptr<render::FrameTarget> target_;
    unsigned wanted_width_ = 640;
    unsigned wanted_height_ = 360;
    render::Camera camera_;
    render::Camera drawn_camera_;
    render::SceneRenderer renderer_;
    render::InterpolationTable interpolation_table_;
    sim::DrawList drawn_;
    const sim::SceneDefinition* fitted_scene_ = nullptr;
    const sim::DrawList* last_list_ = nullptr;
    bool user_moved_camera_ = false;
    bool target_failed_ = false;
    std::optional<PickResult> pick_;
    const SceneHooks* hooks_ = nullptr;
    const sim::SceneDefinition* context_scene_ = nullptr;
    const sim::SceneState* context_state_ = nullptr;
    bool context_play_mode_ = false;
    HudReadout readout_;
    const SessionHud* session_ = nullptr;
    SessionHudRequests* requests_ = nullptr;
    ViewportInput input_;
    bool input_valid_ = false;
    std::array<bool, hook_button_count> held_{};
    std::array<float, hook_button_count> press_world_x_{};
    std::array<float, hook_button_count> press_world_y_{};
    std::array<bool, hook_button_count> dragged_{};
    HudOutput hud_output_;
    bool primary_press_claimed_ = true;
    std::uint32_t hud_flags_ = 0;
};

}
