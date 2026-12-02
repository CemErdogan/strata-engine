function(strata_add_module name)
    cmake_parse_arguments(ARG "ENGINE" "" "SOURCES;PUBLIC_DEPS;PRIVATE_DEPS" ${ARGN})
    add_library(strata_${name} STATIC ${ARG_SOURCES})
    add_library(strata::${name} ALIAS strata_${name})
    target_include_directories(strata_${name} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(strata_${name}
        PRIVATE strata_options ${ARG_PRIVATE_DEPS}
        PUBLIC ${ARG_PUBLIC_DEPS})
    if(ARG_ENGINE)
        target_compile_options(strata_${name} PRIVATE -fno-exceptions -fno-rtti)
    endif()
endfunction()

function(strata_add_test name label)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE strata_options Catch2::Catch2WithMain)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES LABELS "${label}")
endfunction()

function(strata_add_script_test name label)
    add_test(NAME ${name} COMMAND Python3::Interpreter ${ARGN})
    set_tests_properties(${name} PROPERTIES LABELS "${label}")
endfunction()
