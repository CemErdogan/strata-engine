add_executable(strata
    main.cpp
    src/arguments.cpp
    src/command_bench.cpp
    src/command_snapshot_bench.cpp
    src/command_info.cpp
    src/command_run.cpp
    src/command_verify.cpp
    src/command_rollback.cpp
    src/command_studio.cpp
    src/command_capture_ui.cpp
    src/scene_catalog.cpp)
target_include_directories(strata PRIVATE src)
target_link_libraries(strata PRIVATE strata_options strata::core strata::sim strata::net strata::render strata::samples strata::samples_ui strata::studio strata::baseline)
add_custom_command(TARGET strata POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:strata>/assets")
