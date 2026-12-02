include(FetchContent)

if(NOT FETCHCONTENT_BASE_DIR)
    set(FETCHCONTENT_BASE_DIR "${CMAKE_SOURCE_DIR}/build/_deps")
endif()

set(STRATA_DEPENDENCY_PINS "")

function(strata_pin name repository tag commit)
    cmake_parse_arguments(PIN "NO_BUILD" "" "" ${ARGN})
    set(extra "")
    if(PIN_NO_BUILD)
        set(extra SOURCE_SUBDIR strata_no_cmake_build)
    endif()
    FetchContent_Declare(${name}
        GIT_REPOSITORY ${repository}
        GIT_TAG ${commit}
        GIT_PROGRESS OFF
        ${extra}
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/${name}-build"
        SYSTEM
        EXCLUDE_FROM_ALL)
    set(STRATA_DEPENDENCY_PINS ${STRATA_DEPENDENCY_PINS} "${name}|${tag}|${commit}" PARENT_SCOPE)
endfunction()

function(strata_record_pin name tag commit)
    set(STRATA_DEPENDENCY_PINS ${STRATA_DEPENDENCY_PINS} "${name}|${tag}|${commit}" PARENT_SCOPE)
endfunction()

set(STRATA_FREETYPE_TAG VER-2-14-3)
set(STRATA_FREETYPE_COMMIT 0a0221a1347e2f1e07c395263540026e9a0aa7c7)
set(STRATA_HARFBUZZ_TAG 14.1.0)
set(STRATA_HARFBUZZ_COMMIT cfb70b0b91af933a08339c7c8eef459df1098d7b)
set(STRATA_SHEENBIDI_TAG v3.0.0)
set(STRATA_SHEENBIDI_COMMIT cfe430e7375a7845b679adae9d51dac6deaa8858)

strata_pin(sfml https://github.com/SFML/SFML.git 3.1.0 8835b6b955c96fa1ad1278a8dae6f05c4143effc)
strata_pin(imgui_sfml https://github.com/SFML/imgui-sfml.git master e8ee3667f1b1f731e5c9c32be4c544915291f987 NO_BUILD)
strata_pin(imgui https://github.com/ocornut/imgui.git v1.93.1-docking 144727fad6ded3055d388dadc4072c9c25ee1891)
strata_pin(implot https://github.com/epezent/implot.git v1.1 819f200639455a58b6b3d4156b70e4271aeb2d00)
strata_pin(catch2 https://github.com/catchorg/Catch2.git v3.16.1 08092139210881f01a34e60c5f2fd6afa0ea4024)
strata_pin(benchmark https://github.com/google/benchmark.git v1.10.0 a6b4a9f00b36c19af9997d68a1cf6e0b5b3d032c)
strata_pin(entt https://github.com/skypjack/entt.git v4.0.0 85c6bba014049b5de8fad49d25424df2f1f6a8c1)
strata_pin(xxhash https://github.com/Cyan4973/xxHash.git v0.8.4 c87183a77d67f7d37e3d2d1b7eaac5e7c695e4f0)
strata_pin(nlohmann_json https://github.com/nlohmann/json.git v3.12.0 55f93686c01528224f448c19128836e7df245f72)
strata_pin(stb https://github.com/nothings/stb.git master 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
strata_record_pin(freetype ${STRATA_FREETYPE_TAG} ${STRATA_FREETYPE_COMMIT})
strata_record_pin(harfbuzz ${STRATA_HARFBUZZ_TAG} ${STRATA_HARFBUZZ_COMMIT})
strata_record_pin(sheenbidi ${STRATA_SHEENBIDI_TAG} ${STRATA_SHEENBIDI_COMMIT})


FetchContent_Declare(Freetype
    GIT_REPOSITORY https://github.com/freetype/freetype.git
    GIT_TAG ${STRATA_FREETYPE_COMMIT}
    GIT_PROGRESS OFF
    OVERRIDE_FIND_PACKAGE
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/freetype-build"
    PATCH_COMMAND ${CMAKE_COMMAND} -DFREETYPE_DIR=${FETCHCONTENT_BASE_DIR}/freetype-src -P ${FETCHCONTENT_BASE_DIR}/sfml-src/tools/freetype/PatchFreetype.cmake)
FetchContent_Declare(HarfBuzz
    GIT_REPOSITORY https://github.com/harfbuzz/harfbuzz.git
    GIT_TAG ${STRATA_HARFBUZZ_COMMIT}
    GIT_PROGRESS OFF
    OVERRIDE_FIND_PACKAGE
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/harfbuzz-build"
    PATCH_COMMAND ${CMAKE_COMMAND} -DHARFBUZZ_DIR=${FETCHCONTENT_BASE_DIR}/harfbuzz-src -P ${FETCHCONTENT_BASE_DIR}/sfml-src/tools/harfbuzz/PatchHarfBuzz.cmake)
FetchContent_Declare(SheenBidi
    GIT_REPOSITORY https://github.com/Tehreer/SheenBidi.git
    GIT_TAG ${STRATA_SHEENBIDI_COMMIT}
    GIT_PROGRESS OFF
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/sheenbidi-build"
    PATCH_COMMAND ${CMAKE_COMMAND} -DSHEENBIDI_DIR=${FETCHCONTENT_BASE_DIR}/sheenbidi-src -P ${FETCHCONTENT_BASE_DIR}/sfml-src/tools/sheenbidi/PatchSheenBidi.cmake)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SFML_BUILD_AUDIO OFF CACHE BOOL "" FORCE)
set(SFML_BUILD_NETWORK OFF CACHE BOOL "" FORCE)
set(SFML_BUILD_WINDOW ON CACHE BOOL "" FORCE)
set(SFML_BUILD_GRAPHICS ON CACHE BOOL "" FORCE)
set(SFML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SFML_BUILD_TEST_SUITE OFF CACHE BOOL "" FORCE)
set(SFML_BUILD_DOC OFF CACHE BOOL "" FORCE)
set(SFML_INSTALL_PKGCONFIG_FILES OFF CACHE BOOL "" FORCE)
set(SFML_USE_SYSTEM_DEPS OFF CACHE BOOL "" FORCE)
set(SFML_CONFIGURE_EXTRAS OFF CACHE BOOL "" FORCE)

set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
set(CATCH_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(CATCH_DEVELOPMENT_BUILD OFF CACHE BOOL "" FORCE)

set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BENCHMARK_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_LIBPFM OFF CACHE BOOL "" FORCE)

set(ENTT_INSTALL OFF CACHE BOOL "" FORCE)
set(ENTT_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ENTT_BUILD_DOCS OFF CACHE BOOL "" FORCE)

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(sfml imgui_sfml catch2 benchmark entt nlohmann_json imgui implot xxhash stb)

add_library(strata_imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/imgui_demo.cpp")
target_include_directories(strata_imgui SYSTEM PUBLIC
    "${imgui_SOURCE_DIR}")
add_library(imgui::imgui ALIAS strata_imgui)

find_package(OpenGL REQUIRED)
add_library(strata_imgui_sfml STATIC "${imgui_sfml_SOURCE_DIR}/imgui-SFML.cpp")
target_include_directories(strata_imgui_sfml SYSTEM PUBLIC "${imgui_sfml_SOURCE_DIR}")
target_compile_definitions(strata_imgui_sfml PUBLIC GL_SILENCE_DEPRECATION PRIVATE NDEBUG)
target_link_libraries(strata_imgui_sfml PUBLIC strata_imgui SFML::Graphics PRIVATE OpenGL::GL)
add_library(imgui::sfml ALIAS strata_imgui_sfml)

add_library(strata_implot STATIC
    "${implot_SOURCE_DIR}/implot.cpp"
    "${implot_SOURCE_DIR}/implot_items.cpp"
    "${implot_SOURCE_DIR}/implot_demo.cpp")
target_include_directories(strata_implot SYSTEM PUBLIC "${implot_SOURCE_DIR}")
target_link_libraries(strata_implot PUBLIC strata_imgui)
add_library(implot::implot ALIAS strata_implot)

add_library(strata_xxhash STATIC "${xxhash_SOURCE_DIR}/xxhash.c")
target_include_directories(strata_xxhash SYSTEM PUBLIC "${xxhash_SOURCE_DIR}")
add_library(xxhash::xxhash ALIAS strata_xxhash)

add_library(strata_stb_image_write STATIC "${CMAKE_SOURCE_DIR}/cmake/stb/stb_image_write_impl.c")
target_include_directories(strata_stb_image_write SYSTEM PUBLIC "${stb_SOURCE_DIR}")
add_library(stb::image_write ALIAS strata_stb_image_write)

add_library(strata_stb_image STATIC "${CMAKE_SOURCE_DIR}/cmake/stb/stb_image_impl.c")
target_include_directories(strata_stb_image SYSTEM PUBLIC "${stb_SOURCE_DIR}")
add_library(stb::image ALIAS strata_stb_image)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
