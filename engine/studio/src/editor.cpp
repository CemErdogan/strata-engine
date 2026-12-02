#include "editor.h"

#include <imgui_internal.h>

#include <cstdio>
#include <optional>
#include <string>
#include <utility>

#include "strata/core/stopwatch.h"
#include "theme.h"

namespace strata::studio {
namespace {

constexpr int layout_ready_frame = 2;
constexpr int shortcuts_pinned_frames = 3;
constexpr float shortcuts_window_width = 700.0F;
constexpr const char* dockspace_name = "StrataDockSpace";

bool shortcut_modifier_down() {
    const ImGuiIO& io = ImGui::GetIO();
    return io.KeyCtrl || io.KeySuper;
}

void dim_label(const char* text) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::muted_text(), "%s", text);
    ImGui::SameLine();
}

void toolbar_separator() {
    ImGui::SameLine();
    ImGui::Dummy(ImVec2(6.0F, 0.0F));
    ImGui::SameLine();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(position.x, position.y + 2.0F),
                                        ImVec2(position.x, position.y + ImGui::GetFrameHeight() - 2.0F),
                                        ImGui::GetColorU32(ImGuiCol_Separator));
    ImGui::Dummy(ImVec2(1.0F, 0.0F));
    ImGui::SameLine();
    ImGui::Dummy(ImVec2(6.0F, 0.0F));
    ImGui::SameLine();
}

bool toggle_button(const char* label, bool active, float width) {
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, theme::accent());
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.06F, 0.07F, 0.09F, 1.0F));
    }
    const bool pressed = ImGui::Button(label, ImVec2(width, 0.0F));
    if (active) {
        ImGui::PopStyleColor(2);
    }
    return pressed;
}

ImGuiKey to_imgui_key(ShortcutKey key) {
    switch (key) {
    case ShortcutKey::space:
        return ImGuiKey_Space;
    case ShortcutKey::period:
        return ImGuiKey_Period;
    case ShortcutKey::p:
        return ImGuiKey_P;
    case ShortcutKey::r:
        return ImGuiKey_R;
    case ShortcutKey::e:
        return ImGuiKey_E;
    case ShortcutKey::t:
        return ImGuiKey_T;
    case ShortcutKey::q:
        return ImGuiKey_Q;
    case ShortcutKey::f:
        return ImGuiKey_F;
    case ShortcutKey::d:
        return ImGuiKey_D;
    case ShortcutKey::slash:
        return ImGuiKey_Slash;
    case ShortcutKey::left_bracket:
        return ImGuiKey_LeftBracket;
    case ShortcutKey::right_bracket:
        return ImGuiKey_RightBracket;
    case ShortcutKey::minus:
        return ImGuiKey_Minus;
    case ShortcutKey::equal:
        return ImGuiKey_Equal;
    case ShortcutKey::escape:
        return ImGuiKey_Escape;
    }
    return ImGuiKey_None;
}

std::string format_time_scale(float scale) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%gx", static_cast<double>(scale));
    return buffer;
}

}

Editor::Editor(EditorModel& model, bool force_default_layout)
    : model_(model),
      benchmark_runner_(model.workload_factory, model.thread_choices),
      force_default_layout_(force_default_layout) {
    register_layout_handler(&layout_record_);
}

void Editor::set_play_mode(bool enabled) {
    if (play_mode_ == enabled) {
        return;
    }
    play_mode_ = enabled;
    if (enabled) {
        focus_before_play_.clear();
        const ImGuiContext* context = ImGui::GetCurrentContext();
        if (context != nullptr && context->NavWindow != nullptr && context->NavWindow->RootWindow != nullptr) {
            focus_before_play_ = context->NavWindow->RootWindow->Name;
        }
    } else if (!focus_before_play_.empty()) {
        request_focus(focus_before_play_);
    }
}

void Editor::open_shortcuts() noexcept {
    shortcuts_open_ = true;
    shortcuts_open_frames_ = 0;
}

void Editor::perform(ShortcutAction action) {
    switch (action) {
    case ShortcutAction::focus_seed:
        focus_seed_field_ = !play_mode_;
        return;
    case ShortcutAction::play_mode:
        set_play_mode(!play_mode_);
        return;
    case ShortcutAction::leave_play_mode:
        set_play_mode(false);
        return;
    case ShortcutAction::restore_default_layout:
        if (!play_mode_) {
            reset_layout_requested_ = true;
            visible_ = PanelVisibility{};
        }
        return;
    case ShortcutAction::show_shortcuts:
        if (shortcuts_open_) {
            shortcuts_open_ = false;
        } else {
            open_shortcuts();
        }
        return;
    default:
        apply_model_action(model_, action);
        return;
    }
}

void Editor::load_capture_benchmarks(std::vector<sim::BenchResult> results) {
    benchmark_runner_.load_capture_results(std::move(results));
}

void Editor::before_final_tick_of_frame(EditorModel& model) {
    if (model.network.active()) {
        return;
    }
    const sim::SceneState& viewed = viewed_state(model);
    const bool held = draw_history_.has_current() && draw_history_.current_epoch() == model.world_epoch &&
                      draw_history_.current_tick() == viewed.tick;
    if (held || !viewed.simulation) {
        return;
    }
    const sim::SceneDefinition& scene = viewed_scene(model);
    if (!two_peer_view_active(model)) {
        viewport_.prepare_view(scene, sim::scene_extent(scene, viewed));
    }
    const HudCamera view = viewport_.drawn_view();
    sim::collect_scene_draw_list(scene, viewed,
                                 render::visible_world(view.camera, view.target_width, view.target_height),
                                 draw_list_);
    draw_history_.push(viewed.tick, model.world_epoch, draw_list_);
}

void Editor::render_viewport_texture() {
    const sim::SceneDefinition& scene = viewed_scene(model_);
    const sim::SceneState& viewed = viewed_state(model_);
    core::Stopwatch extract_watch;
    if (two_peer_view_active(model_)) {
        const TwoViewLayout layout = two_view_layout(scene.extent);
        compose_two_peer_list(model_.network, layout, interpolate_ ? interpolation_alpha(model_) : 1.0F, draw_list_);
        viewport_timing_.extract_ms = extract_watch.elapsed_ms();
        const ViewportFrame frame{draw_list_, nullptr, 1.0F};
        const ViewportTiming drawn = viewport_.render_scene(scene, two_view_extent(layout), frame, std::nullopt, nullptr);
        viewport_timing_.build_ms = drawn.build_ms;
        viewport_timing_.submit_ms = drawn.submit_ms;
        return;
    }
    viewport_.prepare_view(scene, sim::scene_extent(scene, viewed));
    const bool presented_session = model_.network.active();
    if (presented_session) {
        compose_local_peer_list(model_.network, interpolate_ ? interpolation_alpha(model_) : 1.0F, draw_list_);
    } else {
        const HudCamera view = viewport_.drawn_view();
        sim::collect_scene_draw_list(scene, viewed,
                                     render::visible_world(view.camera, view.target_width, view.target_height),
                                     draw_list_);
        draw_history_.push(viewed.tick, model_.world_epoch, draw_list_);
    }
    viewport_timing_.extract_ms = extract_watch.elapsed_ms();
    std::optional<ecs::Entity> selected;
    if (!model_.network.active() && selection_alive(model_)) {
        selected = model_.selected;
    }
    const bool physics_panel_open = visible_.physics_debug && !play_mode_;
    const PhysicsDebugToggles toggles = physics_panel_open ? physics_debug_.toggles() : PhysicsDebugToggles{};
    if (physics_panel_open) {
        build_physics_debug_view(viewed, toggles, physics_view_);
    }
    const render::DebugOverlay* overlay =
        physics_panel_open && toggles.any() && !physics_view_.overlay.empty() ? &physics_view_.overlay : nullptr;
    const SceneHooks* scene_hooks = find_scene_hooks(model_.hooks, scene.name);
    if (overlay == nullptr && scene_hooks != nullptr && scene_hooks->draw_overlay != nullptr && viewed.simulation) {
        hook_overlay_.clear();
        scene_hooks->draw_overlay(
            OverlayContext{&scene, &viewed, viewport_.drawn_view(), model_.hud_flags, viewport_.hook_input()},
            hook_overlay_);
        overlay = hook_overlay_.empty() ? nullptr : &hook_overlay_;
    }
    const float alpha = interpolate_ && !presented_session ? interpolation_alpha(model_) : 1.0F;
    ViewportFrame frame{presented_session ? draw_list_ : draw_history_.current(),
                        interpolate_ && !presented_session ? draw_history_.previous() : nullptr, alpha};
    const ViewportTiming drawn =
        viewport_.render_scene(scene, sim::scene_extent(scene, viewed), frame, selected, overlay);
    viewport_timing_.build_ms = drawn.build_ms;
    viewport_timing_.submit_ms = drawn.submit_ms;
}

void Editor::request_focus(std::string_view panel_title) {
    pending_focus_ = std::string(panel_title);
}

void Editor::apply_pending_focus() {
    if (!pending_focus_.empty() && layout_ready_) {
        ImGui::SetWindowFocus(pending_focus_.c_str());
        pending_focus_.clear();
    }
}

void Editor::handle_shortcuts() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) {
        return;
    }
    const bool command = shortcut_modifier_down();
    const bool shift = io.KeyShift;
    for (const ShortcutBinding& binding : shortcut_bindings()) {
        if (binding.command != command || binding.shift != shift) {
            continue;
        }
        if (ImGui::IsKeyPressed(to_imgui_key(binding.key), binding.repeats)) {
            perform(binding.action);
            return;
        }
    }
}

void Editor::menu_item(const char* label, ShortcutAction action) {
    const ShortcutBinding* binding = find_binding(action);
    const char* key_label = binding != nullptr ? binding->key_label.data() : nullptr;
    if (ImGui::MenuItem(label, key_label)) {
        perform(action);
    }
}

void Editor::draw_menu_bar() {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    if (ImGui::BeginMenu("File")) {
        menu_item("Quit", ShortcutAction::quit);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Simulation")) {
        menu_item(model_.playing ? "Pause" : "Play", ShortcutAction::play_pause);
        menu_item("Step", ShortcutAction::step);
        menu_item("Restart", ShortcutAction::restart);
        ImGui::Separator();
        menu_item("Previous scene", ShortcutAction::previous_scene);
        menu_item("Next scene", ShortcutAction::next_scene);
        menu_item("Cycle thread count", ShortcutAction::cycle_threads);
        ImGui::Separator();
        menu_item("Play mode", ShortcutAction::play_mode);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        ImGui::MenuItem("Viewport", nullptr, &visible_.viewport);
        ImGui::MenuItem("Console", nullptr, &visible_.console);
        ImGui::MenuItem("Statistics", nullptr, &visible_.statistics);
        ImGui::MenuItem("Scene Launcher", nullptr, &visible_.scene_launcher);
        ImGui::MenuItem("Entity Inspector", nullptr, &visible_.entity_inspector);
        ImGui::MenuItem("Archetype Browser", nullptr, &visible_.archetype_browser);
        ImGui::MenuItem("Benchmark Runner", nullptr, &visible_.benchmark_runner);
        ImGui::MenuItem("Schedule Graph", nullptr, &visible_.schedule_graph);
        ImGui::MenuItem("Job Timeline", nullptr, &visible_.job_timeline);
        ImGui::MenuItem("Replay Scrubber", nullptr, &visible_.replay_scrubber);
        ImGui::MenuItem("Determinism Monitor", nullptr, &visible_.determinism_monitor);
        ImGui::MenuItem("Snapshot Inspector", nullptr, &visible_.snapshot_inspector);
        ImGui::MenuItem("Physics Debug", nullptr, &visible_.physics_debug);
        ImGui::MenuItem("Network Simulator", nullptr, &visible_.network_simulator);
        ImGui::Separator();
        menu_item("Restore default layout", ShortcutAction::restore_default_layout);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        menu_item("Keyboard shortcuts", ShortcutAction::show_shortcuts);
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

void Editor::draw_toolbar() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float height = ImGui::GetFrameHeight() + 2.0F * 8.0F;
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0F, 8.0F));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    if (ImGui::BeginViewportSideBar("##toolbar", viewport, ImGuiDir_Up, height, flags)) {
        dim_label("Scene");
        ImGui::SetNextItemWidth(130.0F);
        const std::string_view scene_name = current_scene(model_).name;
        if (ImGui::BeginCombo("##scene", std::string(scene_name).c_str())) {
            const auto scenes = model_.catalog->scenes();
            for (std::size_t index = 0; index < scenes.size(); ++index) {
                const std::string name(scenes[index].name);
                if (ImGui::Selectable(name.c_str(), index == model_.scene_index)) {
                    select_scene(model_, index);
                }
            }
            ImGui::EndCombo();
        }
        toolbar_separator();
        if (toggle_button("Play", model_.playing, 64.0F)) {
            model_.playing = true;
        }
        ImGui::SameLine();
        if (toggle_button("Pause", !model_.playing, 64.0F)) {
            perform(ShortcutAction::pause);
        }
        ImGui::SameLine();
        if (ImGui::Button("Step", ImVec2(64.0F, 0.0F))) {
            perform(ShortcutAction::step);
        }
        ImGui::SameLine();
        if (ImGui::Button("Restart", ImVec2(76.0F, 0.0F))) {
            perform(ShortcutAction::restart);
        }
        toolbar_separator();
        dim_label("Seed");
        ImGui::SetNextItemWidth(120.0F);
        if (focus_seed_field_) {
            ImGui::SetKeyboardFocusHere();
            focus_seed_field_ = false;
        }
        if (ImGui::InputScalar("##seed", ImGuiDataType_U64, &model_.seed_field, nullptr, nullptr, "%llu",
                               ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsDecimal)) {
            apply_seed(model_, model_.seed_field);
        }
        toolbar_separator();
        dim_label("Threads");
        ImGui::SetNextItemWidth(80.0F);
        const std::string thread_text = std::to_string(model_.threads);
        if (ImGui::BeginCombo("##threads", thread_text.c_str())) {
            for (const std::uint32_t choice : model_.thread_choices) {
                const std::string label = std::to_string(choice);
                if (ImGui::Selectable(label.c_str(), choice == model_.threads)) {
                    set_threads(model_, choice);
                }
            }
            ImGui::EndCombo();
        }
        toolbar_separator();
        dim_label("Speed");
        ImGui::SetNextItemWidth(84.0F);
        if (ImGui::BeginCombo("##speed", format_time_scale(current_time_scale(model_)).c_str())) {
            for (std::size_t index = 0; index < time_scale_options.size(); ++index) {
                if (ImGui::Selectable(format_time_scale(time_scale_options[index]).c_str(),
                                      index == model_.time_scale_index)) {
                    model_.time_scale_index = index;
                }
            }
            ImGui::EndCombo();
        }
        toolbar_separator();
        if (toggle_button("Play mode", play_mode_, 96.0F)) {
            perform(ShortcutAction::play_mode);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void Editor::draw_status_bar() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float height = ImGui::GetTextLineHeight() + 2.0F * 7.0F;
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0F, 7.0F));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg));
    if (ImGui::BeginViewportSideBar("##statusbar", viewport, ImGuiDir_Down, height, flags)) {
        const ImVec4 muted = theme::muted_text();
        const auto field = [&](const char* name, const char* value) {
            ImGui::TextColored(muted, "%s", name);
            ImGui::SameLine(0.0F, 6.0F);
            ImGui::TextUnformatted(value);
            ImGui::SameLine(0.0F, 24.0F);
        };
        char value[64];
        const sim::SceneState& viewed = viewed_state(model_);
        std::snprintf(value, sizeof(value), "%llu", static_cast<unsigned long long>(viewed.tick));
        field("tick", value);
        if (model_.tick_ms.size() == 0) {
            field("tick time", "-");
        } else {
            std::snprintf(value, sizeof(value), "%.4f ms", model_.tick_ms.latest());
            field("tick time", value);
        }
        if (model_.frame_ms.size() == 0) {
            field("frame", "-");
        } else {
            std::snprintf(value, sizeof(value), "%.2f ms", model_.frame_ms.latest());
            field("frame", value);
        }
        if (const auto entities = sim::scene_entity_count(viewed)) {
            std::snprintf(value, sizeof(value), "%zu", *entities);
            field("entities", value);
        } else {
            field("entities", "n/a");
        }
        std::snprintf(value, sizeof(value), "%u", model_.threads);
        field("threads", value);
        if (const auto hash = viewed_state_hash(model_)) {
            std::snprintf(value, sizeof(value), "%016llx", static_cast<unsigned long long>(*hash));
            field("state hash", value);
        } else {
            field("state hash", "n/a");
        }
        if (model_.playing && model_.catch_up.below_real_time()) {
            std::snprintf(value, sizeof(value), "slow motion %.0f%% of real time",
                          model_.catch_up.speed_ratio() * 100.0);
            ImGui::TextColored(ImVec4(1.0F, 0.72F, 0.30F, 1.0F), "%s", value);
            ImGui::SameLine(0.0F, 24.0F);
        }
        ImGui::TextColored(muted, "%s", model_.playing ? "running" : "paused");
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void Editor::build_default_layout(ImGuiID dockspace_id, const ImGuiViewport& viewport) {
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace_id, viewport.WorkSize);
    ImGuiID center = dockspace_id;
    const ImGuiID left_column = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, left_column_fraction, nullptr, &center);
    ImGuiID left_top = left_column;
    const ImGuiID left_bottom =
        ImGui::DockBuilderSplitNode(left_top, ImGuiDir_Down, left_bottom_fraction, nullptr, &left_top);
    const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, right_column_fraction, nullptr, &center);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, bottom_row_fraction, nullptr, &center);
    for (const DockEntry& entry : default_dock_entries) {
        ImGuiID node = center;
        switch (entry.area) {
        case DockArea::center:
            node = center;
            break;
        case DockArea::right:
            node = right;
            break;
        case DockArea::left_top:
            node = left_top;
            break;
        case DockArea::left_bottom:
            node = left_bottom;
            break;
        case DockArea::bottom:
            node = bottom;
            break;
        }
        ImGui::DockBuilderDockWindow(std::string(entry.title).c_str(), node);
    }
    ImGui::DockBuilderFinish(dockspace_id);
}

void Editor::draw_dockspace() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImGuiID dockspace_id = ImGui::GetID(dockspace_name);
    ImGui::DockSpaceOverViewport(dockspace_id, viewport,
                                 play_mode_ ? ImGuiDockNodeFlags_KeepAliveOnly : ImGuiDockNodeFlags_None);
    if (play_mode_ || frame_index_ < layout_ready_frame) {
        return;
    }
    if (!layout_ready_) {
        const ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockspace_id);
        const bool has_saved_layout = node != nullptr && node->IsSplitNode();
        const bool saved_is_current = has_saved_layout && layout_is_current(layout_record_);
        if (saved_is_current && !force_default_layout_) {
            layout_restored_ = true;
            model_.log->write(core::LogSeverity::debug, "dock layout restored from saved settings");
        } else {
            layout_outdated_ = has_saved_layout && !saved_is_current && !force_default_layout_;
            build_default_layout(dockspace_id, *viewport);
            model_.log->write(core::LogSeverity::debug, layout_outdated_
                                                            ? "saved dock layout belongs to another panel set, "
                                                              "default dock layout built"
                                                            : "default dock layout built");
        }
        layout_ready_ = true;
    } else if (reset_layout_requested_) {
        build_default_layout(dockspace_id, *viewport);
        model_.log->write(core::LogSeverity::info, "default dock layout restored");
    }
    reset_layout_requested_ = false;
}

void Editor::draw_play_mode() {
    draw_dockspace();
    model_.timing_wanted = false;
    apply_timing_capture(model_);
    draw_viewport_window(true);
}

void Editor::draw_viewport_window(bool in_play_mode) {
    const sim::SceneDefinition& scene = viewed_scene(model_);
    viewport_.set_scene_context(find_scene_hooks(model_.hooks, scene.name), &scene, &viewed_state(model_),
                                in_play_mode);
    HudReadout readout = hud_readout_of(model_);
    readout.frame.has_render_times = !model_.synthetic_timing;
    if (readout.frame.has_render_times) {
        readout.frame.extract_ms = viewport_timing_.extract_ms;
        readout.frame.build_ms = viewport_timing_.build_ms;
        readout.frame.submit_ms = viewport_timing_.submit_ms;
    }
    viewport_.set_hud_readout(readout);
    viewport_.set_hud_flags(model_.hud_flags);
    session_requests_ = SessionHudRequests{};
    if (two_peer_view_active(model_)) {
        session_hud_ = build_session_hud(model_.network, two_view_layout(scene.extent));
        viewport_.set_session_hud(&session_hud_, &session_requests_);
    } else {
        session_hud_ = SessionHud{};
        viewport_.set_session_hud(nullptr, nullptr);
    }
    if (in_play_mode) {
        viewport_.draw_full_window();
    } else {
        viewport_.draw_panel(&visible_.viewport);
    }
    apply_scene_hook_input(model_, viewport_.hook_input());
    apply_hud_output(model_, viewport_.hud_output());
    apply_session_requests(model_, session_requests_);
    if (const std::optional<PickResult> pick = viewport_.take_pick(); pick && !model_.network.active()) {
        model_.selected = pick->entity;
    }
}

void Editor::draw_shortcuts_window() {
    if (!shortcuts_open_) {
        return;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (shortcuts_open_frames_ < shortcuts_pinned_frames) {
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5F, 0.5F));
        ++shortcuts_open_frames_;
    }
    ImGui::SetNextWindowSize(ImVec2(shortcuts_window_width, 0.0F), ImGuiCond_Always);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoCollapse;
    if (ImGui::Begin("Keyboard Shortcuts", &shortcuts_open_, flags)) {
        ImGui::TextColored(theme::muted_text(),
                           "Ctrl and Cmd are interchangeable. Shortcuts are ignored while a text field has focus.");
        for (const ShortcutGroup group : {ShortcutGroup::simulation, ShortcutGroup::scene, ShortcutGroup::view,
                                          ShortcutGroup::application}) {
            ImGui::SeparatorText(std::string(group_title(group)).c_str());
            constexpr ImGuiTableFlags table_flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                                    ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings;
            const std::string table_id = "##shortcuts_" + std::string(group_title(group));
            if (ImGui::BeginTable(table_id.c_str(), 3, table_flags)) {
                ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 2.0F);
                ImGui::TableSetupColumn("Also reachable from", ImGuiTableColumnFlags_WidthStretch, 2.6F);
                ImGui::TableHeadersRow();
                for (const ShortcutBinding& binding : shortcut_bindings()) {
                    if (binding.group != group) {
                        continue;
                    }
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(theme::accent(), "%s", std::string(binding.key_label).c_str());
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(std::string(binding.name).c_str());
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextColored(theme::muted_text(), "%s", std::string(binding.where).c_str());
                }
                ImGui::EndTable();
            }
        }
        const SceneHooks* scene_hooks = find_scene_hooks(model_.hooks, viewed_scene(model_).name);
        if (scene_hooks != nullptr && !scene_hooks->bindings.empty()) {
            const std::string title = "Scene: " + std::string(scene_hooks->scene);
            ImGui::SeparatorText(title.c_str());
            constexpr ImGuiTableFlags scene_table_flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                                          ImGuiTableFlags_SizingStretchProp |
                                                          ImGuiTableFlags_NoSavedSettings;
            constexpr std::size_t binding_groups = 3;
            if (ImGui::BeginTable("##shortcuts_scene", static_cast<int>(binding_groups * 2), scene_table_flags)) {
                for (std::size_t group = 0; group < binding_groups; ++group) {
                    ImGui::PushID(static_cast<int>(group));
                    ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1.0F);
                    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 1.9F);
                    ImGui::PopID();
                }
                ImGui::TableHeadersRow();
                const std::size_t rows = (scene_hooks->bindings.size() + binding_groups - 1) / binding_groups;
                for (std::size_t row = 0; row < rows; ++row) {
                    ImGui::TableNextRow();
                    for (std::size_t group = 0; group < binding_groups; ++group) {
                        const std::size_t index = row + group * rows;
                        if (index >= scene_hooks->bindings.size()) {
                            continue;
                        }
                        const HookBinding& binding = scene_hooks->bindings[index];
                        ImGui::TableSetColumnIndex(static_cast<int>(group * 2));
                        ImGui::TextColored(theme::accent(), "%s", std::string(binding.key).c_str());
                        ImGui::TableSetColumnIndex(static_cast<int>(group * 2 + 1));
                        ImGui::TextUnformatted(std::string(binding.action).c_str());
                    }
                }
                ImGui::EndTable();
            }
        }
    }
    ImGui::End();
}

void Editor::draw_panels() {
    if (!layout_ready_) {
        return;
    }
    if (visible_.viewport) {
        draw_viewport_window(false);
    } else {
        apply_scene_hook_input(model_, nullptr);
    }
    if (visible_.scene_launcher) {
        scene_launcher_.draw(&visible_.scene_launcher, model_);
    }
    if (visible_.entity_inspector) {
        entity_inspector_.draw(&visible_.entity_inspector, model_);
    }
    if (visible_.archetype_browser) {
        archetype_browser_.draw(&visible_.archetype_browser, model_);
    }
    if (visible_.benchmark_runner) {
        benchmark_runner_.draw(&visible_.benchmark_runner, model_);
    }
    if (visible_.schedule_graph) {
        schedule_graph_.draw(&visible_.schedule_graph, model_);
    }
    if (visible_.job_timeline) {
        job_timeline_.draw(&visible_.job_timeline, model_);
    }
    if (visible_.statistics) {
        statistics_.draw(&visible_.statistics, model_);
    }
    if (visible_.replay_scrubber) {
        replay_scrubber_.draw(&visible_.replay_scrubber, model_);
    }
    if (visible_.determinism_monitor) {
        determinism_monitor_.draw(&visible_.determinism_monitor, model_);
    }
    if (visible_.snapshot_inspector) {
        snapshot_inspector_.draw(&visible_.snapshot_inspector, model_);
    }
    if (visible_.physics_debug) {
        physics_debug_.draw(&visible_.physics_debug, physics_view_);
    }
    if (visible_.network_simulator) {
        network_simulator_.draw(&visible_.network_simulator, model_);
    }
    model_.timing_wanted = visible_.job_timeline && job_timeline_.wants_capture();
    apply_timing_capture(model_);
    if (visible_.console) {
        console_.draw(&visible_.console, *model_.log);
    }
}

void Editor::draw() {
    service_monitor(model_);
    handle_shortcuts();
    if (play_mode_) {
        draw_play_mode();
    } else {
        draw_menu_bar();
        draw_toolbar();
        draw_status_bar();
        draw_dockspace();
        draw_panels();
    }
    draw_shortcuts_window();
    apply_pending_focus();
    ++frame_index_;
}

}
