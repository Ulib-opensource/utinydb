cmake_minimum_required(VERSION 3.14)
project(utinydb VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(UTINYDB_BUILD_TESTS "Build the test suite" ON)
option(UTINYDB_BUILD_EXAMPLES "Build examples (demo, bench)" ON)
option(UTINYDB_THREAD_SAFE "Enable recursive-mutex thread safety (POSIX)" OFF)
option(UTINYDB_WERROR "Treat warnings as errors" ON)

# ---- Dependencies (sibling checkouts, same layout as the Makefile) ----
set(UTINYDB_DEPS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH
    "Directory containing ulist/, uio/ and uprintf/ checkouts")

set(ULIST_DIR  "${UTINYDB_DEPS_ROOT}/ulist")
set(UIO_DIR    "${UTINYDB_DEPS_ROOT}/uio")
set(UPRINTF_DIR "${UTINYDB_DEPS_ROOT}/uprintf")

file(GLOB ULIST_SOURCES "${ULIST_DIR}/src/*.c")

add_library(utinydb STATIC
    src/utinydb.c
    src/utinydb_json.c
    src/utinydb_csv.c
    src/uquery.c
    ${ULIST_SOURCES}
    ${UIO_DIR}/uio.c
    ${UPRINTF_DIR}/src/uprintf.c
)

# PUBLIC: utinydb.h includes ulist.h/uio.h/uprintf.h, so consumers need them
target_include_directories(utinydb PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${ULIST_DIR}/include>
    $<BUILD_INTERFACE:${UIO_DIR}>
    $<BUILD_INTERFACE:${UPRINTF_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_include_directories(utinydb PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(MSVC)
    target_compile_options(utinydb PRIVATE /W4)
else()
    target_compile_options(utinydb PRIVATE
        -Wall -Wextra -Wpedantic
        $<$<BOOL:${UTINYDB_WERROR}>:-Werror>
    )
endif()

if(UTINYDB_THREAD_SAFE)
    if(WIN32)
        message(FATAL_ERROR "UTINYDB_THREAD_SAFE requires POSIX threads")
    endif()
    target_compile_definitions(utinydb PUBLIC UTINYDB_THREAD_SAFE)
    find_package(Threads REQUIRED)
    target_link_libraries(utinydb PUBLIC Threads::Threads)
endif()

# ---- Tests ----
if(UTINYDB_BUILD_TESTS)
    enable_testing()
    add_executable(utinydb_tests tests/test_main.c)
    target_include_directories(utinydb_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/tests
    )
    target_link_libraries(utinydb_tests PRIVATE utinydb)
    # fixtures are opened with paths relative to the source tree
    add_test(NAME utinydb COMMAND utinydb_tests
             WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endif()

# ---- Examples ----
if(UTINYDB_BUILD_EXAMPLES)
    add_executable(utinydb_demo examples/demo.c)
    target_link_libraries(utinydb_demo PRIVATE utinydb)

    add_executable(utinydb_bench examples/bench.c)
    target_link_libraries(utinydb_bench PRIVATE utinydb)
endif()

# ---- Install ----
include(GNUInstallDirs)
install(TARGETS utinydb EXPORT utinydbTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES include/utinydb.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT utinydbTargets
        FILE utinydbTargets.cmake
        NAMESPACE utinydb::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/utinydb)
