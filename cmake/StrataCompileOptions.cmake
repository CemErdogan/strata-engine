option(STRATA_ORDERED_MERGE "Combine parallel partial results in canonical order" ON)
set(STRATA_CONTACT_ORDER "cell" CACHE STRING "Canonical order in which the physics solver visits contacts")
set_property(CACHE STRATA_CONTACT_ORDER PROPERTY STRINGS pair cell)
if(NOT STRATA_CONTACT_ORDER STREQUAL "pair" AND NOT STRATA_CONTACT_ORDER STREQUAL "cell")
    message(FATAL_ERROR "STRATA_CONTACT_ORDER must be pair or cell, not ${STRATA_CONTACT_ORDER}")
endif()

add_compile_options(-ffp-contract=off)

if(STRATA_SANITIZER)
    add_compile_options(-fsanitize=${STRATA_SANITIZER} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${STRATA_SANITIZER})
    if(STRATA_SANITIZER STREQUAL "undefined")
        add_compile_options(-fno-sanitize-recover=all -fno-sanitize=vptr)
        add_link_options(-fno-sanitize-recover=all -fno-sanitize=vptr)
    endif()
endif()

set(STRATA_WARNING_FLAGS
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wconversion
    -Wsign-conversion
    -Wnon-virtual-dtor
    -Wold-style-cast
    -Wimplicit-fallthrough
    -Werror)

add_library(strata_options INTERFACE)
target_compile_features(strata_options INTERFACE cxx_std_23)
target_compile_options(strata_options INTERFACE ${STRATA_WARNING_FLAGS})
