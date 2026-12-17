cmake_minimum_required(VERSION 3.24)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

project(undying
    VERSION 0.1.0
    DESCRIPTION "Undying — 2.5D Cooperative Zombie Survival Shooter"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(UNDYING_BUILD_CLIENT "Build the SDL3 game client" ON)
option(UNDYING_BUILD_SERVER "Build the headless authoritative server" ON)
option(UNDYING_BUILD_TESTS "Build automated Catch2 test suite" ON)

# Project-only warning flags (kept off third-party vendored libraries)
add_library(undying_warnings INTERFACE)
if(MSVC)
    target_compile_options(undying_warnings INTERFACE /W4 /permissive-)
else()
    target_compile_options(undying_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

# Vendored dependencies
add_subdirectory(vendor)

# Helper to stage config/ (and optionally media/) next to an executable.
# Runs on every build, not just when the executable relinks, so config/media
# edits never leave stale staged files behind.
function(undying_stage_runtime_files target_name)
    cmake_parse_arguments(ARG "WITH_MEDIA" "" "" ${ARGN})
    set(_stage_commands
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/config"
            "$<TARGET_FILE_DIR:${target_name}>/config"
    )
    if(ARG_WITH_MEDIA)
        list(APPEND _stage_commands
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_SOURCE_DIR}/media"
                "$<TARGET_FILE_DIR:${target_name}>/media"
        )
    endif()
    add_custom_target(${target_name}_stage_runtime ALL
        ${_stage_commands}
        DEPENDS ${target_name}
        COMMENT "Staging runtime files for ${target_name}"
    )
endfunction()

# Core libraries & executables
add_subdirectory(src/common)

if(UNDYING_BUILD_SERVER)
    add_subdirectory(src/server)
endif()

if(UNDYING_BUILD_CLIENT)
    add_subdirectory(src/client)
endif()

if(UNDYING_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
