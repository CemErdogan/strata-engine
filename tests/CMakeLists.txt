strata_add_test(test_core quick test_core.cpp)
target_link_libraries(test_core PRIVATE strata::core)

strata_add_test(test_core_diagnostics quick test_core_diagnostics.cpp)
target_link_libraries(test_core_diagnostics PRIVATE strata::core)

foreach(core_test test_core_math test_core_allocators test_core_containers test_core_rng test_core_logging)
    strata_add_test(${core_test} quick ${core_test}.cpp)
    target_link_libraries(${core_test} PRIVATE strata::core)
endforeach()

strata_add_test(test_core_hash quick test_core_hash.cpp)
target_link_libraries(test_core_hash PRIVATE strata::core xxhash::xxhash)

strata_add_test(test_modules quick test_modules.cpp)
target_link_libraries(test_modules PRIVATE
    strata::core strata::jobs strata::ecs strata::sim strata::net
    strata::render strata::studio strata::baseline strata::samples)

strata_add_test(test_dependencies full test_dependencies.cpp)
target_link_libraries(test_dependencies PRIVATE
    imgui::imgui implot::implot EnTT::EnTT
    xxhash::xxhash nlohmann_json::nlohmann_json stb::image_write benchmark::benchmark)

strata_add_script_test(lint_self_test quick "${CMAKE_SOURCE_DIR}/scripts/lint_no_comments.py" --self-test)
strata_add_script_test(lint_project quick "${CMAKE_SOURCE_DIR}/scripts/lint_no_comments.py" --root "${CMAKE_SOURCE_DIR}")
strata_add_script_test(layering quick "${CMAKE_SOURCE_DIR}/scripts/check_layering.py" --root "${CMAKE_SOURCE_DIR}")
strata_add_script_test(layering_self_test quick "${CMAKE_SOURCE_DIR}/scripts/check_layering.py" --self-test)

strata_add_test(test_render_offscreen quick test_render_offscreen.cpp)
target_link_libraries(test_render_offscreen PRIVATE strata::render)

strata_add_test(test_render_batch quick test_render_batch.cpp)
target_link_libraries(test_render_batch PRIVATE strata::render)

strata_add_test(test_run_cli quick test_run_cli.cpp)
target_link_libraries(test_run_cli PRIVATE strata::core strata::sim nlohmann_json::nlohmann_json stb::image)
target_compile_definitions(test_run_cli PRIVATE STRATA_EXECUTABLE="$<TARGET_FILE:strata>")
add_dependencies(test_run_cli strata)

add_library(png_compare STATIC png_compare.cpp)
target_include_directories(png_compare PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(png_compare PUBLIC strata_options stb::image)

add_executable(test_ui_capture test_ui_capture.cpp)
target_link_libraries(test_ui_capture PRIVATE strata_options Catch2::Catch2WithMain png_compare)
add_test(NAME test_ui_capture COMMAND test_ui_capture "~[cross_thread]")
set_tests_properties(test_ui_capture PROPERTIES LABELS quick)
add_test(NAME test_ui_capture_cross_thread COMMAND test_ui_capture "[cross_thread]")
set_tests_properties(test_ui_capture_cross_thread PROPERTIES LABELS "quick;cross_thread;default_order")
target_compile_definitions(test_ui_capture PRIVATE
    STRATA_EXECUTABLE="$<TARGET_FILE:strata>"
    STRATA_REFERENCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/reference/ui")
add_dependencies(test_ui_capture strata)

add_executable(test_scene_frame test_scene_frame.cpp)
target_link_libraries(test_scene_frame PRIVATE strata_options Catch2::Catch2WithMain png_compare)
add_test(NAME test_scene_frame COMMAND test_scene_frame "~[cross_thread]")
set_tests_properties(test_scene_frame PROPERTIES LABELS quick)
add_test(NAME test_scene_frame_cross_thread COMMAND test_scene_frame "[cross_thread]")
set_tests_properties(test_scene_frame_cross_thread PROPERTIES LABELS "quick;cross_thread;default_order")
target_compile_definitions(test_scene_frame PRIVATE
    STRATA_EXECUTABLE="$<TARGET_FILE:strata>"
    STRATA_FRAME_REFERENCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/reference/frames")
add_dependencies(test_scene_frame strata)

strata_add_test(test_scene_catalog quick test_scene_catalog.cpp)
target_link_libraries(test_scene_catalog PRIVATE strata::sim strata::samples)

add_executable(test_studio_hooks test_studio_hooks.cpp)
target_link_libraries(test_studio_hooks PRIVATE strata_options Catch2::Catch2WithMain strata::studio strata::samples_ui png_compare)
target_include_directories(test_studio_hooks PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
target_compile_definitions(test_studio_hooks PRIVATE STRATA_REFERENCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/reference/ui")
add_test(NAME test_studio_hooks COMMAND test_studio_hooks)
set_tests_properties(test_studio_hooks PROPERTIES LABELS quick PROCESSORS 4 TIMEOUT 300)

add_executable(test_swarm_garden test_swarm_garden.cpp)
target_link_libraries(test_swarm_garden PRIVATE strata_options Catch2::Catch2WithMain strata::samples strata::samples_ui strata::studio png_compare)
target_include_directories(test_swarm_garden PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
add_test(NAME swarm_garden COMMAND test_swarm_garden "~[stationarity]")
set_tests_properties(swarm_garden PROPERTIES LABELS quick PROCESSORS 8 TIMEOUT 900)
add_test(NAME swarm_garden_stationarity COMMAND test_swarm_garden "[stationarity]")
set_tests_properties(swarm_garden_stationarity PROPERTIES LABELS quick RUN_SERIAL TRUE TIMEOUT 900)

strata_add_test(test_scene_inspection quick test_scene_inspection.cpp)
target_link_libraries(test_scene_inspection PRIVATE strata::render)

strata_add_test(test_studio_layout full test_studio_layout.cpp)
target_compile_definitions(test_studio_layout PRIVATE STRATA_EXECUTABLE="$<TARGET_FILE:strata>")
add_dependencies(test_studio_layout strata)

if(NOT STRATA_SANITIZER)
    add_library(gl_context_guard SHARED gl_guard/gl_context_guard.mm)
    target_link_libraries(gl_context_guard PRIVATE "-framework AppKit")
    target_compile_options(gl_context_guard PRIVATE -fno-objc-arc)
    strata_add_script_test(no_gl_context_without_frame quick
        "${CMAKE_CURRENT_SOURCE_DIR}/gl_context_guard.py" "$<TARGET_FILE:strata>" "$<TARGET_FILE:gl_context_guard>")
endif()

foreach(ecs_test test_ecs_storage test_ecs_systems test_ecs_model)
    strata_add_test(${ecs_test} quick ${ecs_test}.cpp)
    target_link_libraries(${ecs_test} PRIVATE strata::ecs)
endforeach()

add_executable(test_ecs_schedule test_ecs_schedule.cpp)
target_link_libraries(test_ecs_schedule PRIVATE strata_options Catch2::Catch2WithMain strata::ecs)
add_test(NAME test_ecs_schedule COMMAND test_ecs_schedule "~[cross_thread]")
set_tests_properties(test_ecs_schedule PROPERTIES LABELS quick PROCESSORS 8 TIMEOUT 600)
add_test(NAME test_ecs_schedule_cross_thread COMMAND test_ecs_schedule "[cross_thread]")
set_tests_properties(test_ecs_schedule_cross_thread PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 600)

add_executable(test_parallel_determinism test_parallel_determinism.cpp)
target_link_libraries(test_parallel_determinism PRIVATE strata_options Catch2::Catch2WithMain strata::baseline strata::sim)
add_test(NAME parallel_determinism_short COMMAND test_parallel_determinism "[quick]")
set_tests_properties(parallel_determinism_short PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)
add_test(NAME parallel_determinism_long COMMAND test_parallel_determinism "[full]")
set_tests_properties(parallel_determinism_long PROPERTIES LABELS "full;cross_thread" PROCESSORS 8 TIMEOUT 1800)

add_executable(test_particles_hash test_particles_hash.cpp)
target_link_libraries(test_particles_hash PRIVATE strata_options Catch2::Catch2WithMain)
target_compile_definitions(test_particles_hash PRIVATE STRATA_EXECUTABLE="$<TARGET_FILE:strata>")
add_dependencies(test_particles_hash strata)
add_test(NAME particles_hash_short COMMAND test_particles_hash "[short]")
set_tests_properties(particles_hash_short PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 600)
add_test(NAME particles_hash_600 COMMAND test_particles_hash "[long]")
set_tests_properties(particles_hash_600 PROPERTIES LABELS "full;cross_thread" PROCESSORS 8 TIMEOUT 900)

strata_add_test(test_sim_particles quick test_sim_particles.cpp)
target_link_libraries(test_sim_particles PRIVATE strata::sim)

strata_add_test(test_workload_equivalence quick test_workload_equivalence.cpp)
target_link_libraries(test_workload_equivalence PRIVATE strata::baseline strata::sim)

strata_add_test(test_spatial_grid quick test_spatial_grid.cpp)
target_link_libraries(test_spatial_grid PRIVATE strata::sim)
set_tests_properties(test_spatial_grid PROPERTIES PROCESSORS 8 TIMEOUT 600)

strata_add_test(test_bench_cli quick test_bench_cli.cpp)
target_link_libraries(test_bench_cli PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(test_bench_cli PRIVATE STRATA_EXECUTABLE="$<TARGET_FILE:strata>")
add_dependencies(test_bench_cli strata)

strata_add_test(test_benchmark_session quick test_benchmark_session.cpp)
target_link_libraries(test_benchmark_session PRIVATE strata::studio strata::baseline)
target_compile_definitions(test_benchmark_session PRIVATE STRATA_EXECUTABLE="$<TARGET_FILE:strata>")
add_dependencies(test_benchmark_session strata)

add_test(NAME plot_aggregate COMMAND "${CMAKE_SOURCE_DIR}/scripts/run_python_test.sh" "${CMAKE_CURRENT_SOURCE_DIR}/test_plot_aggregate.py")
set_tests_properties(plot_aggregate PROPERTIES LABELS quick SKIP_RETURN_CODE 77)
add_test(NAME evaluation_tables COMMAND "${CMAKE_SOURCE_DIR}/scripts/run_python_test.sh" "${CMAKE_SOURCE_DIR}/scripts/tables.py" --results "${CMAKE_SOURCE_DIR}/results" --check "${CMAKE_SOURCE_DIR}/docs/EVALUATION.md")
set_tests_properties(evaluation_tables PROPERTIES LABELS quick SKIP_RETURN_CODE 77)

foreach(jobs_test test_jobs_deque test_jobs_timing test_jobs_parallel_for test_jobs_task_group)
    strata_add_test(${jobs_test} quick ${jobs_test}.cpp)
    target_link_libraries(${jobs_test} PRIVATE strata::jobs)
    set_tests_properties(${jobs_test} PROPERTIES TIMEOUT 300)
endforeach()

add_executable(test_jobs_stress test_jobs_stress.cpp)
target_link_libraries(test_jobs_stress PRIVATE strata_options Catch2::Catch2WithMain strata::jobs)
foreach(stress_threads 1 2 8 14)
    add_test(NAME jobs_stress_t${stress_threads} COMMAND test_jobs_stress "[t${stress_threads}]")
    set_tests_properties(jobs_stress_t${stress_threads} PROPERTIES
        LABELS full PROCESSORS ${stress_threads} TIMEOUT 600)
endforeach()

strata_add_test(test_studio_models quick test_studio_models.cpp)
target_link_libraries(test_studio_models PRIVATE strata::studio)
target_include_directories(test_studio_models PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
set_tests_properties(test_studio_models PROPERTIES PROCESSORS 4 TIMEOUT 300)

strata_add_test(test_studio_physics_debug quick test_studio_physics_debug.cpp)
target_link_libraries(test_studio_physics_debug PRIVATE strata::studio)
target_include_directories(test_studio_physics_debug PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
set_tests_properties(test_studio_physics_debug PROPERTIES PROCESSORS 4 TIMEOUT 300)

strata_add_test(test_studio_network quick test_studio_network.cpp)
target_link_libraries(test_studio_network PRIVATE strata::studio)
target_include_directories(test_studio_network PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
set_tests_properties(test_studio_network PROPERTIES PROCESSORS 4 TIMEOUT 300)

strata_add_test(test_studio_shell quick test_studio_shell.cpp)
target_link_libraries(test_studio_shell PRIVATE strata::studio)
target_include_directories(test_studio_shell PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
set_tests_properties(test_studio_shell PROPERTIES PROCESSORS 4 TIMEOUT 300)

add_executable(test_studio_replay test_studio_replay.cpp)
target_link_libraries(test_studio_replay PRIVATE strata_options Catch2::Catch2WithMain strata::studio)
target_include_directories(test_studio_replay PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
add_test(NAME test_studio_replay COMMAND test_studio_replay "~[cross_thread]")
set_tests_properties(test_studio_replay PROPERTIES LABELS quick PROCESSORS 4 TIMEOUT 300)
add_test(NAME test_studio_replay_cross_thread COMMAND test_studio_replay "[cross_thread]")
set_tests_properties(test_studio_replay_cross_thread PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 600)

strata_add_test(test_sim_swarm quick test_sim_swarm.cpp)
target_link_libraries(test_sim_swarm PRIVATE strata::sim)

strata_add_test(test_merge_order quick test_merge_order.cpp)
target_link_libraries(test_merge_order PRIVATE strata::sim)
set_tests_properties(test_merge_order PROPERTIES PROCESSORS 8 TIMEOUT 600)

strata_add_test(test_determinism_rules quick test_determinism_rules.cpp)
target_link_libraries(test_determinism_rules PRIVATE strata::core nlohmann_json::nlohmann_json)
target_compile_definitions(test_determinism_rules PRIVATE
    STRATA_COMPILE_COMMANDS="${CMAKE_BINARY_DIR}/compile_commands.json"
    STRATA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

add_executable(test_record_replay test_record_replay.cpp)
target_link_libraries(test_record_replay PRIVATE strata_options Catch2::Catch2WithMain strata::sim)
add_test(NAME record_replay COMMAND test_record_replay "~[cross_thread]")
set_tests_properties(record_replay PROPERTIES LABELS quick TIMEOUT 600)
add_test(NAME record_replay_threads COMMAND test_record_replay "[cross_thread]")
set_tests_properties(record_replay_threads PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)

add_executable(test_golden_hashes test_golden_hashes.cpp)
target_link_libraries(test_golden_hashes PRIVATE strata_options Catch2::Catch2WithMain strata::sim strata::samples)
target_compile_definitions(test_golden_hashes PRIVATE STRATA_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
add_test(NAME golden_hashes_quick COMMAND test_golden_hashes "[quick]")
set_tests_properties(golden_hashes_quick PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT STRATA_SANITIZER)
    add_test(NAME golden_hashes_full COMMAND test_golden_hashes "[full]")
    set_tests_properties(golden_hashes_full PROPERTIES LABELS "full;cross_thread" PROCESSORS 8 TIMEOUT 1800)
endif()

add_executable(verify_determinism_driver
    verify_determinism_driver.cpp
    "${CMAKE_SOURCE_DIR}/app/src/command_verify.cpp"
    "${CMAKE_SOURCE_DIR}/app/src/arguments.cpp")
target_include_directories(verify_determinism_driver PRIVATE "${CMAKE_SOURCE_DIR}/app/src")
target_link_libraries(verify_determinism_driver PRIVATE strata_options strata::sim)

strata_add_test(test_verify_cli quick test_verify_cli.cpp)
target_compile_definitions(test_verify_cli PRIVATE
    STRATA_EXECUTABLE="$<TARGET_FILE:strata>"
    STRATA_VERIFY_DRIVER="$<TARGET_FILE:verify_determinism_driver>")
add_dependencies(test_verify_cli strata verify_determinism_driver)
set_tests_properties(test_verify_cli PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)

add_executable(test_snapshot test_snapshot.cpp)
target_link_libraries(test_snapshot PRIVATE strata_options Catch2::Catch2WithMain strata::sim)
add_test(NAME snapshot_restore COMMAND test_snapshot "~[cross_thread]")
set_tests_properties(snapshot_restore PROPERTIES LABELS quick TIMEOUT 900)
add_test(NAME snapshot_restore_threads COMMAND test_snapshot "[cross_thread]")
set_tests_properties(snapshot_restore_threads PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)

strata_add_test(test_snapshot_cli quick test_snapshot_cli.cpp)
target_link_libraries(test_snapshot_cli PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(test_snapshot_cli PRIVATE STRATA_EXECUTABLE="$<TARGET_FILE:strata>")
add_dependencies(test_snapshot_cli strata)
set_tests_properties(test_snapshot_cli PROPERTIES PROCESSORS 2 TIMEOUT 600)

strata_add_test(test_w1_stationarity quick test_w1_stationarity.cpp)
target_link_libraries(test_w1_stationarity PRIVATE strata::baseline strata::sim)
set_tests_properties(test_w1_stationarity PROPERTIES TIMEOUT 600)

strata_add_test(test_physics quick test_physics.cpp)
target_link_libraries(test_physics PRIVATE strata::sim)
set_tests_properties(test_physics PROPERTIES PROCESSORS 8 TIMEOUT 600)

add_executable(test_rollback test_rollback.cpp)
target_link_libraries(test_rollback PRIVATE strata_options Catch2::Catch2WithMain strata::net)
add_test(NAME rollback_session COMMAND test_rollback "~[cross_thread]")
set_tests_properties(rollback_session PROPERTIES LABELS quick TIMEOUT 900)
add_test(NAME rollback_session_threads COMMAND test_rollback "[cross_thread]")
set_tests_properties(rollback_session_threads PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)

add_executable(test_rubble_towers test_rubble_towers.cpp)
target_link_libraries(test_rubble_towers PRIVATE strata_options Catch2::Catch2WithMain strata::samples strata::samples_ui strata::studio)
target_include_directories(test_rubble_towers PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
add_test(NAME rubble_towers COMMAND test_rubble_towers "~[cross_thread]~[collapse]")
set_tests_properties(rubble_towers PROPERTIES LABELS quick PROCESSORS 4 TIMEOUT 900)
add_test(NAME rubble_towers_cross_thread COMMAND test_rubble_towers "[cross_thread]")
set_tests_properties(rubble_towers_cross_thread PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)
add_test(NAME rubble_towers_collapse COMMAND test_rubble_towers "[collapse]")
set_tests_properties(rubble_towers_collapse PROPERTIES LABELS "quick;cross_thread;default_order" PROCESSORS 2 TIMEOUT 900)

add_executable(test_last_block test_last_block.cpp)
target_link_libraries(test_last_block PRIVATE strata_options Catch2::Catch2WithMain strata::samples)
target_include_directories(test_last_block PRIVATE "${CMAKE_SOURCE_DIR}/samples/src")
add_test(NAME last_block COMMAND test_last_block "~[cross_thread]")
set_tests_properties(last_block PROPERTIES LABELS quick PROCESSORS 2 TIMEOUT 900)
add_test(NAME last_block_cross_thread COMMAND test_last_block "[cross_thread]")
set_tests_properties(last_block_cross_thread PROPERTIES LABELS "quick;cross_thread" PROCESSORS 8 TIMEOUT 900)

add_executable(test_studio_last_block test_studio_last_block.cpp)
target_link_libraries(test_studio_last_block PRIVATE strata_options Catch2::Catch2WithMain strata::samples strata::samples_ui strata::studio)
target_include_directories(test_studio_last_block PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src"
                                                         "${CMAKE_SOURCE_DIR}/samples/src")
add_test(NAME studio_last_block COMMAND test_studio_last_block)
set_tests_properties(studio_last_block PROPERTIES LABELS quick PROCESSORS 2 TIMEOUT 900)

add_executable(test_studio_pointer test_studio_pointer.cpp)
target_link_libraries(test_studio_pointer PRIVATE strata_options Catch2::Catch2WithMain strata::samples strata::samples_ui strata::studio)
target_include_directories(test_studio_pointer PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
add_test(NAME studio_pointer COMMAND test_studio_pointer)
set_tests_properties(studio_pointer PROPERTIES LABELS quick PROCESSORS 2 TIMEOUT 900)

add_executable(test_studio_catch_up test_studio_catch_up.cpp)
target_link_libraries(test_studio_catch_up PRIVATE strata_options Catch2::Catch2WithMain strata::studio)
target_include_directories(test_studio_catch_up PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
add_test(NAME test_studio_catch_up COMMAND test_studio_catch_up)
set_tests_properties(test_studio_catch_up PROPERTIES LABELS quick PROCESSORS 2 TIMEOUT 300)

add_executable(test_echo_arena test_echo_arena.cpp)
target_link_libraries(test_echo_arena PRIVATE strata_options Catch2::Catch2WithMain strata::samples strata::net strata::sim)
add_test(NAME echo_arena COMMAND test_echo_arena "~[cross_thread]")
set_tests_properties(echo_arena PROPERTIES LABELS quick PROCESSORS 4 TIMEOUT 900)

add_executable(test_studio_echo test_studio_echo.cpp)
target_link_libraries(test_studio_echo PRIVATE strata_options Catch2::Catch2WithMain strata::samples strata::samples_ui strata::studio)
target_include_directories(test_studio_echo PRIVATE "${CMAKE_SOURCE_DIR}/engine/studio/src")
add_test(NAME studio_echo COMMAND test_studio_echo)
set_tests_properties(studio_echo PROPERTIES LABELS quick PROCESSORS 4 TIMEOUT 600)
