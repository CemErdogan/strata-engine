strata_add_module(studio
    SOURCES src/module_name.cpp src/theme.cpp src/imgui_setup.cpp src/editor_model.cpp src/catch_up.cpp src/viewport_view.cpp
            src/console_panel.cpp src/statistics_panel.cpp src/scene_launcher_panel.cpp
            src/entity_inspector_panel.cpp src/archetype_browser_panel.cpp src/benchmark_runner_panel.cpp
            src/benchmark_session.cpp src/schedule_model.cpp src/timeline_model.cpp src/schedule_graph_panel.cpp
            src/job_timeline_panel.cpp src/replay_model.cpp src/monitor_model.cpp
            src/snapshot_model.cpp src/editor_history.cpp src/replay_scrubber_panel.cpp
            src/determinism_monitor_panel.cpp src/snapshot_inspector_panel.cpp
            src/physics_debug_model.cpp src/physics_debug_panel.cpp src/network_model.cpp
            src/session_view.cpp src/network_simulator_panel.cpp src/editor.cpp src/studio_session.cpp src/capture_ui.cpp src/headless_editor.cpp
            src/shortcuts.cpp src/viewport_pick.cpp src/frame_pacing.cpp src/asset_paths.cpp src/layout_spec.cpp src/scene_hooks.cpp src/hud.cpp
    PUBLIC_DEPS strata::render
    PRIVATE_DEPS imgui::imgui implot::implot imgui::sfml)
target_compile_definitions(strata_studio PRIVATE GL_SILENCE_DEPRECATION STRATA_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets")
target_include_directories(strata_studio PRIVATE src)
if(APPLE)
    target_link_libraries(strata_studio PRIVATE "-framework CoreGraphics")
endif()
