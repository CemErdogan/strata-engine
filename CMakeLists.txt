cmake_minimum_required(VERSION 3.28)

project(strata VERSION 0.1.0 LANGUAGES C CXX OBJC OBJCXX)

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "" FORCE)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(STRATA_SANITIZER "" CACHE STRING "Sanitizer applied to every target: address, undefined, thread or empty")
set_property(CACHE STRATA_SANITIZER PROPERTY STRINGS "" address undefined thread)

include(StrataCompileOptions)
include(StrataModule)
include(StrataFeatureProbe)
include(StrataDependencies)

enable_testing()

add_subdirectory(engine)
add_subdirectory(baseline)
add_subdirectory(samples)
add_subdirectory(app)
add_subdirectory(tests)
add_subdirectory(bench)
