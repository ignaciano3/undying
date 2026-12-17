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

# Helper to stage config/ (and optionally media/) next to an executable
function(undying_stage_runtime_files target_name)
    cmake_parse_arguments(ARG "WITH_MEDIA" "" "" ${ARGN})
    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/config"
            "$<TARGET_FILE_DIR:${target_name}>/config"
        COMMENT "Staging config/ for ${target_name}"
    )
    if(ARG_WITH_MEDIA)
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_SOURCE_DIR}/media"
                "$<TARGET_FILE_DIR:${target_name}>/media"
            COMMENT "Staging media/ for ${target_name}"
        )
    endif()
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
