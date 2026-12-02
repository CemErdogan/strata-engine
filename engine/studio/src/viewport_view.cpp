#include "viewport_view.h"

#include <SFML/Graphics/RenderTexture.hpp>
#include <imgui-SFML.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>

#include "strata/core/stopwatch.h"
#include "strata/render/entity_picking.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr float fit_margin_fraction = 0.08F;
constexpr float click_distance_squared = 16.0F;
constexpr float drag_threshold_pixels = 4.0F;

}

void ViewportView::prepare_view(const sim::SceneDefinition& scene, const sim::WorldExtent& extent) {
    if (target_failed_) {
        return;
    }
    if (!target_ || target_->width() != wanted_width_ || target_->height() != wanted_height_) {
        target_ = std::make_unique<render::FrameTarget>(wanted_width_, wanted_height_);
    }
    if (fitted_scene_ != &scene) {
        fitted_scene_ = &scene;
        user_moved_camera_ = false;
    }
    if (!user_moved_camera_) {
        camera_ = render::fit_camera(extent.width, extent.height, target_->width(), target_->height(),
                                     fit_margin_fraction);
    }
}

ViewportTiming ViewportView::render_scene(const sim::SceneDefinition& scene, const sim::WorldExtent& extent,
                                          const ViewportFrame& frame, std::optional<ecs::Entity> selected,
                                          const render::DebugOverlay* overlay) {
    ViewportTiming timing;
    if (target_failed_) {
        return timing;
    }
    prepare_view(scene, extent);
    const render::Rgba background{scene.background.r, scene.background.g, scene.background.b,
                                  scene.background.a};
    if (!target_->clear(background)) {
        target_failed_ = true;
        return timing;
    }
    core::Stopwatch watch;
    const sim::DrawList* drawn = &frame.current;
    if (frame.previous != nullptr && frame.alpha < 1.0F) {
        render::interpolate_draw_list(*frame.previous, frame.current, frame.alpha, interpolation_table_, drawn_);
        drawn = &drawn_;
    }
    render::SceneDrawOptions options;
    options.highlighted = selected;
    options.overlay = overlay;
    options.grid = hooks_ == nullptr || !hooks_->hides_world_grid;
    options.extent_width = extent.width;
    options.extent_height = extent.height;
    last_list_ = drawn;
    drawn_camera_ = camera_;
    renderer_.build(*drawn, camera_, target_->width(), target_->height(), options);
    timing.build_ms = watch.lap_ms();
    if (!target_->draw(renderer_.batch(), renderer_.atlas()) || !target_->present()) {
        target_failed_ = true;
    }
    timing.submit_ms = watch.lap_ms();
    return timing;
}

HudCamera ViewportView::drawn_view() const noexcept {
    HudCamera view;
    view.camera = camera_;
    view.target_width = wanted_width_;
    view.target_height = wanted_height_;
    return view;
}

std::optional<PickResult> ViewportView::take_pick() noexcept {
    const std::optional<PickResult> result = pick_;
    pick_.reset();
    return result;
}

void ViewportView::set_camera(const render::Camera& camera) noexcept {
    camera_ = camera;
    user_moved_camera_ = true;
}

void ViewportView::set_scene_context(const SceneHooks* hooks, const sim::SceneDefinition* scene,
                                     const sim::SceneState* state, bool play_mode) noexcept {
    hooks_ = hooks;
    context_scene_ = scene;
    context_state_ = state;
    context_play_mode_ = play_mode;
}

bool ViewportView::scene_claims_press(const ViewportMapping& mapping) const {
    if (context_state_ == nullptr || !context_state_->simulation) {
        return true;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const render::Point2 pixel = screen_to_target_pixel(mapping, io.MousePos.x, io.MousePos.y);
    const render::Point2 world = render::pixel_to_world(camera_, pixel, mapping.target_width, mapping.target_height);
    return hooks_->claims_primary_press(*context_state_, world.x, world.y);
}

void ViewportView::apply_camera_input(const ViewportMapping& mapping, bool primary_pans) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool dragging = (primary_pans && ImGui::IsMouseDragging(ImGuiMouseButton_Left, drag_threshold_pixels)) ||
                          ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0F);
    if (dragging && (io.MouseDelta.x != 0.0F || io.MouseDelta.y != 0.0F)) {
        pan_camera_by_screen_delta(camera_, mapping, io.MouseDelta.x, io.MouseDelta.y);
        user_moved_camera_ = true;
    }
    if (io.MouseWheel != 0.0F) {
        zoom_camera_at_screen(camera_, mapping, io.MousePos.x, io.MousePos.y, io.MouseWheel);
        user_moved_camera_ = true;
    }
}

void ViewportView::update_pick(const ViewportMapping& mapping) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left) || last_list_ == nullptr) {
        return;
    }
    const float travel_x = io.MousePos.x - io.MouseClickedPos[ImGuiMouseButton_Left].x;
    const float travel_y = io.MousePos.y - io.MouseClickedPos[ImGuiMouseButton_Left].y;
    if (travel_x * travel_x + travel_y * travel_y > click_distance_squared) {
        return;
    }
    const std::optional<ecs::Entity> hit = pick_at_screen(*last_list_, drawn_camera_, mapping, io.MousePos.x, io.MousePos.y);
    pick_ = PickResult{hit ? *hit : ecs::null_entity};
}

void ViewportView::collect_hook_input(const ViewportMapping& mapping, bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    ViewportInput input;
    input.hovered = hovered;
    input.focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    input.play_mode = context_play_mode_;
    input.modifier_down = io.KeyCtrl || io.KeySuper || io.KeyAlt;
    input.tick = context_state_ != nullptr ? context_state_->tick : 0;
    const render::Point2 pixel = screen_to_target_pixel(mapping, io.MousePos.x, io.MousePos.y);
    const render::Point2 world = render::pixel_to_world(camera_, pixel, mapping.target_width, mapping.target_height);
    input.world_x = world.x;
    input.world_y = world.y;
    input.wheel = hovered ? io.MouseWheel : 0.0F;
    input.hud_flags = hud_flags_;
    constexpr std::array<ImGuiMouseButton, hook_button_count> buttons = {ImGuiMouseButton_Left, ImGuiMouseButton_Right,
                                                                         ImGuiMouseButton_Middle};
    for (std::size_t index = 0; index < hook_button_count; ++index) {
        const bool pressed = hovered && ImGui::IsMouseClicked(buttons[index]);
        if (pressed) {
            held_[index] = true;
            dragged_[index] = false;
            press_world_x_[index] = world.x;
            press_world_y_[index] = world.y;
        }
        if (held_[index] && ImGui::IsMouseDragging(buttons[index], drag_threshold_pixels)) {
            dragged_[index] = true;
        }
        input.button_dragged[index] = dragged_[index];
        input.press_world_x[index] = press_world_x_[index];
        input.press_world_y[index] = press_world_y_[index];
        input.button_pressed[index] = pressed;
        input.button_down[index] = held_[index] && ImGui::IsMouseDown(buttons[index]);
        input.button_released[index] = held_[index] && ImGui::IsMouseReleased(buttons[index]);
        if (!ImGui::IsMouseDown(buttons[index])) {
            held_[index] = false;
        }
    }
    constexpr std::array<ImGuiKey, hook_key_count> keys = {
        ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Space,
        ImGuiKey_W,         ImGuiKey_A,          ImGuiKey_S,       ImGuiKey_D,         ImGuiKey_Q,
        ImGuiKey_E,         ImGuiKey_F,          ImGuiKey_R,       ImGuiKey_X,         ImGuiKey_Z,
        ImGuiKey_C,         ImGuiKey_H,          ImGuiKey_I,       ImGuiKey_J,         ImGuiKey_K,
        ImGuiKey_L,         ImGuiKey_U,          ImGuiKey_O,       ImGuiKey_G,         ImGuiKey_T,
        ImGuiKey_N,         ImGuiKey_B,          ImGuiKey_V,       ImGuiKey_1,         ImGuiKey_2,
        ImGuiKey_3,         ImGuiKey_4};
    const bool over_viewport = hovered || ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);
    const bool nothing_focused = !ImGui::IsWindowFocused(ImGuiFocusedFlags_AnyWindow);
    if (!io.WantTextInput && (input.focused || over_viewport || nothing_focused || context_play_mode_)) {
        for (std::size_t index = 0; index < hook_key_count; ++index) {
            input.key_down[index] = ImGui::IsKeyDown(keys[index]);
            input.key_pressed[index] = ImGui::IsKeyPressed(keys[index], false);
        }
    }
    input_ = input;
    input_valid_ = true;
}

bool ViewportView::hud_active() const noexcept {
    return hooks_ != nullptr && hooks_->draw_hud != nullptr && context_scene_ != nullptr && context_state_ != nullptr &&
           context_state_->simulation;
}

void ViewportView::draw_hud(const ViewportMapping& mapping) {
    if (!hud_active()) {
        return;
    }
    HudContext context;
    context.readout = readout_;
    context.scene = context_scene_;
    context.state = context_state_;
    context.viewport = ScreenRect{mapping.origin_x, mapping.origin_y, mapping.width, mapping.height};
    context.play_mode = context_play_mode_;
    context.camera = HudCamera{drawn_camera_, mapping.target_width, mapping.target_height};
    context.session = session_;
    context.requests = requests_;
    context.hud_flags = hud_flags_;
    context.input = input_valid_ ? &input_ : nullptr;
    context.output = &hud_output_;
    hooks_->draw_hud(context);
}

void ViewportView::draw_content(bool full_window) {
    input_valid_ = false;
    hud_output_.clear();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    wanted_width_ = static_cast<unsigned>(std::max(16.0F, std::floor(available.x)));
    wanted_height_ = static_cast<unsigned>(std::max(16.0F, std::floor(available.y)));
    sf::RenderTexture* texture = nullptr;
    if (target_ && !target_failed_) {
        if (auto native = target_->native_texture()) {
            texture = *native;
        }
    }
    if (texture == nullptr) {
        ImGui::SetCursorPos(ImVec2(16.0F, 16.0F));
        ImGui::TextDisabled(target_failed_ ? "viewport target unavailable" : "preparing viewport");
        return;
    }
    ImGui::Image(*texture, sf::Vector2f(available.x, available.y));
    const ImVec2 corner = ImGui::GetItemRectMin();
    ViewportMapping mapping;
    mapping.origin_x = corner.x;
    mapping.origin_y = corner.y;
    mapping.width = available.x;
    mapping.height = available.y;
    mapping.target_width = target_->width();
    mapping.target_height = target_->height();
    const bool hovered = ImGui::IsItemHovered();
    const bool primary_claimed = hooks_ != nullptr && hooks_->claims_primary_button;
    const bool decides_per_press = primary_claimed && hooks_->claims_primary_press != nullptr;
    if (decides_per_press && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        primary_press_claimed_ = scene_claims_press(mapping);
    }
    if (hovered) {
        apply_camera_input(mapping,
                           primary_drag_pans_camera(primary_claimed, decides_per_press, primary_press_claimed_));
        if (!primary_claimed) {
            update_pick(mapping);
        }
    }
    if (hooks_ != nullptr && (hooks_->map_input != nullptr || hooks_->map_player_command != nullptr)) {
        collect_hook_input(mapping, hovered);
    }
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    char label[96];
    if (full_window) {
        std::snprintf(label, sizeof(label), "Esc leaves play mode   Space pauses   Ctrl+/ lists the shortcuts");
    } else {
        std::snprintf(label, sizeof(label), "%.2f px/unit   center (%.1f, %.1f)", static_cast<double>(camera_.scale),
                      static_cast<double>(camera_.center_x), static_cast<double>(camera_.center_y));
    }
    if (!(hud_active() && hooks_->hides_camera_readout)) {
        const ImVec2 text_size = ImGui::CalcTextSize(label);
        const ImVec2 box_min(corner.x + 10.0F, corner.y + 10.0F);
        const ImVec2 box_max(box_min.x + text_size.x + 16.0F, box_min.y + text_size.y + 10.0F);
        draw_list->AddRectFilled(box_min, box_max, IM_COL32(15, 17, 22, 200), 4.0F);
        draw_list->AddText(ImVec2(box_min.x + 8.0F, box_min.y + 5.0F), ImGui::GetColorU32(theme::muted_text()), label);
    }
    draw_hud(mapping);
}

void ViewportView::draw_panel(bool* open) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
    const bool visible =
        ImGui::Begin("Viewport", open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (visible) {
        draw_content(false);
    }
    ImGui::End();
}

void ViewportView::draw_full_window() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                                       ImGuiWindowFlags_NoNav;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    const bool visible = ImGui::Begin("##play_mode_viewport", nullptr, flags);
    ImGui::PopStyleVar(2);
    if (visible) {
        draw_content(true);
    }
    ImGui::End();
}

}
