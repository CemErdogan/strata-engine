try_compile(STRATA_PARALLEL_STL_COMPILES
    "${CMAKE_BINARY_DIR}/probes/parallel_stl"
    SOURCES "${CMAKE_SOURCE_DIR}/cmake/probes/parallel_stl.cpp"
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)

if(STRATA_PARALLEL_STL_COMPILES)
    set(STRATA_HAS_PARALLEL_STL 1)
else()
    set(STRATA_HAS_PARALLEL_STL 0)
endif()

message(STATUS "Parallel STL (std::execution::par) compiles and links: ${STRATA_HAS_PARALLEL_STL}")

try_compile(STRATA_STD_MOVE_ONLY_FUNCTION_COMPILES
    "${CMAKE_BINARY_DIR}/probes/move_only_function"
    SOURCES "${CMAKE_SOURCE_DIR}/cmake/probes/move_only_function.cpp"
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)

if(STRATA_STD_MOVE_ONLY_FUNCTION_COMPILES)
    set(STRATA_HAS_STD_MOVE_ONLY_FUNCTION 1)
else()
    set(STRATA_HAS_STD_MOVE_ONLY_FUNCTION 0)
endif()

message(STATUS "std::move_only_function available: ${STRATA_HAS_STD_MOVE_ONLY_FUNCTION}")
