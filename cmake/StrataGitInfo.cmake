execute_process(COMMAND git rev-parse HEAD
    WORKING_DIRECTORY "${SOURCE_DIR}"
    OUTPUT_VARIABLE commit
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE commit_status
    ERROR_QUIET)
if(NOT commit_status EQUAL 0)
    set(commit "unknown")
    set(dirty "false")
else()
    execute_process(COMMAND git status --porcelain
        WORKING_DIRECTORY "${SOURCE_DIR}"
        OUTPUT_VARIABLE status_output
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(status_output STREQUAL "")
        set(dirty "false")
    else()
        set(dirty "true")
    endif()
endif()

set(content "#pragma once\n\nnamespace strata::core::git_state {\n\ninline constexpr const char* commit = \"${commit}\";\ninline constexpr bool dirty = ${dirty};\n\n}\n")
set(existing "")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" existing)
endif()
if(NOT existing STREQUAL content)
    file(WRITE "${OUTPUT}" "${content}")
endif()
