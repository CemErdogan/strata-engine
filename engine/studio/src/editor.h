#pragma once

#include <imgui.h>

#include <string>
#include <string_view>
#include <vector>

#include "archetype_browser_panel.h"
#include "benchmark_runner_panel.h"
#include "console_panel.h"
#include "determinism_monitor_panel.h"
#include "editor_model.h"
#include "entity_inspector_panel.h"
#include "layout_spec.h"
#include "network_simulator_panel.h"
#include "job_timeline_panel.h"
#include "replay_scrubber_panel.h"
#include "schedule_graph_panel.h"
#include "physics_debug_panel.h"
#include "scene_launcher_panel.h"
#include "session_view.h"
#include "shortcuts.h"
#include "snapshot_inspector_panel.h"
#include "statistics_panel.h"
#include "strata/render/draw_history.h"
#include "strata/sim/draw_list.h"
#include "viewport_view.h"

namespace strata::studio {

struct PanelVisibility {
    bool viewport = true;
    bool console = true;
    bool statistics = true;
    bool scene_launcher = true;
    bool entity_inspector = true;
    bool archetype_browser = true;
    bool benchmark_runner = true;
    bool schedule_graph = true;
    bool job_timeline = true;
    bool replay_scrubber = true;
    bool determinism_monitor = true;
    bool snapshot_inspector = true;
    bool physics_debug = true;
    bool network_simulator = true;
};

class Editor : public TickObserver {
public:
    Editor(EditorModel& model, bool force_default_layout);
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    void render_viewport_texture();
    void before_final_tick_of_frame(EditorModel& model) override;
    void set_interpolation(bool enabled) noexcept { interpolate_ = enabled; }
    const ViewportTiming& viewport_timing() const noexcept { return viewport_timing_; }
    void draw();
    void request_focus(std::string_view panel_title);
    void set_physics_debug_toggles(const PhysicsDebugToggles& toggles) noexcept { physics_debug_.set_toggles(toggles); }
    void load_capture_benchmarks(std::vector<sim::BenchResult> results);
    bool layout_restored() const noexcept { return layout_restored_; }
    bool layout_ready() const noexcept { return layout_ready_; }
    bool layout_outdated() const noexcept { return layout_outdated_; }
    bool play_mode() const noexcept { return play_mode_; }
    const render::Camera& viewport_camera() const noexcept { return viewport_.camera(); }
    const HudOutput& hud_output() const noexcept { return viewport_.hud_output(); }
    void set_play_mode(bool enabled);
    void open_shortcuts() noexcept;
    void perform(ShortcutAction action);

private:
    void handle_shortcuts();
    void draw_menu_bar();
    void draw_toolbar();
    void draw_status_bar();
    void draw_dockspace();
    void draw_play_mode();
    void draw_shortcuts_window();
    void menu_item(const char* label, ShortcutAction action);
    void build_default_layout(ImGuiID dockspace_id, const ImGuiViewport& viewport);
    void draw_panels();
    void draw_viewport_window(bool in_play_mode);
    void apply_pending_focus();

    EditorModel& model_;
    ViewportView viewport_;
    ConsolePanel console_;
    StatisticsPanel statistics_;
    SceneLauncherPanel scene_launcher_;
    EntityInspectorPanel entity_inspector_;
    ArchetypeBrowserPanel archetype_browser_;
    BenchmarkRunnerPanel benchmark_runner_;
    ScheduleGraphPanel schedule_graph_;
    JobTimelinePanel job_timeline_;
    ReplayScrubberPanel replay_scrubber_;
    DeterminismMonitorPanel determinism_monitor_;
    SnapshotInspectorPanel snapshot_inspector_;
    PhysicsDebugPanel physics_debug_;
    NetworkSimulatorPanel network_simulator_;
    PhysicsDebugView physics_view_;
    sim::DrawList draw_list_;
    SessionHud session_hud_;
    SessionHudRequests session_requests_;
    render::DrawHistory draw_history_;
    ViewportTiming viewport_timing_;
    render::DebugOverlay hook_overlay_;
    bool interpolate_ = false;
    PanelVisibility visible_;
    bool force_default_layout_;
    bool layout_restored_ = false;
    bool layout_ready_ = false;
    bool reset_layout_requested_ = false;
    bool focus_seed_field_ = false;
    bool play_mode_ = false;
    std::string focus_before_play_;
    bool shortcuts_open_ = false;
    int shortcuts_open_frames_ = 0;
    bool layout_outdated_ = false;
    LayoutRecord layout_record_;
    int frame_index_ = 0;
    std::string pending_focus_;
};

}
