configure_file(feature_config.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/strata/core/feature_config.h")

string(TOUPPER "${CMAKE_BUILD_TYPE}" strata_build_type_upper)
set(STRATA_INFO_BUILD_TYPE "${CMAKE_BUILD_TYPE}")
set(strata_flag_list -std=c++23)
list(APPEND strata_flag_list ${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${strata_build_type_upper}})
if(CMAKE_OSX_ARCHITECTURES)
    list(APPEND strata_flag_list -arch ${CMAKE_OSX_ARCHITECTURES})
elseif(APPLE)
    list(APPEND strata_flag_list -arch ${CMAKE_HOST_SYSTEM_PROCESSOR})
endif()
list(APPEND strata_flag_list -ffp-contract=off)
if(STRATA_SANITIZER)
    list(APPEND strata_flag_list -fsanitize=${STRATA_SANITIZER} -fno-omit-frame-pointer)
    if(STRATA_SANITIZER STREQUAL "undefined")
        list(APPEND strata_flag_list -fno-sanitize-recover=all -fno-sanitize=vptr)
    endif()
endif()
list(APPEND strata_flag_list ${STRATA_WARNING_FLAGS})
separate_arguments(strata_flag_list NATIVE_COMMAND "${strata_flag_list}")
list(REMOVE_ITEM strata_flag_list "")
list(JOIN strata_flag_list " " STRATA_INFO_COMPILE_FLAGS)
set(STRATA_INFO_ENGINE_FLAGS "-fno-exceptions -fno-rtti")
if(STRATA_ORDERED_MERGE)
    set(STRATA_INFO_ORDERED_MERGE true)
else()
    set(STRATA_INFO_ORDERED_MERGE false)
endif()

if(STRATA_CONTACT_ORDER STREQUAL "cell")
    set(STRATA_INFO_CELL_CONTACT_ORDER true)
else()
    set(STRATA_INFO_CELL_CONTACT_ORDER false)
endif()

set(STRATA_INFO_PIN_ROWS "")
set(STRATA_INFO_PIN_COUNT 0)
foreach(pin IN LISTS STRATA_DEPENDENCY_PINS)
    string(REPLACE "|" ";" pin_fields "${pin}")
    list(GET pin_fields 0 pin_name)
    list(GET pin_fields 1 pin_tag)
    list(GET pin_fields 2 pin_commit)
    string(APPEND STRATA_INFO_PIN_ROWS "    Pin{\"${pin_name}\", \"${pin_tag}\", \"${pin_commit}\"},\n")
    math(EXPR STRATA_INFO_PIN_COUNT "${STRATA_INFO_PIN_COUNT} + 1")
endforeach()
configure_file(build_config.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/strata/core/build_config.h" @ONLY)

set(strata_git_header "${CMAKE_CURRENT_BINARY_DIR}/generated/strata/core/git_info.h")
add_custom_target(strata_git_info
    BYPRODUCTS "${strata_git_header}"
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_SOURCE_DIR} -DOUTPUT=${strata_git_header}
            -P "${CMAKE_SOURCE_DIR}/cmake/StrataGitInfo.cmake"
    VERBATIM)

strata_add_module(core ENGINE
    SOURCES src/module_name.cpp src/feature_probe.cpp src/machine_info.cpp src/build_info.cpp src/info_json.cpp
            src/log_buffer.cpp src/sample_window.cpp src/math_functions.cpp src/angle.cpp src/mat3.cpp
            src/assertion.cpp src/aligned_block.cpp src/linear_arena.cpp src/worker_scratch.cpp
            src/pool_allocator.cpp src/chunk_allocator.cpp src/hash64.cpp src/logger.cpp src/radix_sort.cpp
    PRIVATE_DEPS xxhash::xxhash)
add_dependencies(strata_core strata_git_info)
target_include_directories(strata_core PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/generated")
