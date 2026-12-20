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
    target_compile_options(undying_warnings INTERFACE
        $<$<COMPILE_LANGUAGE:C,CXX>:/W4>
        $<$<COMPILE_LANGUAGE:C,CXX>:/permissive->
    )
else()
    target_compile_options(undying_warnings INTERFACE
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wall>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wextra>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wpedantic>
    )
endif()
if(WIN32)
    target_compile_definitions(undying_warnings INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# Vendored dependencies
add_subdirectory(vendor)

# Helper to stage config/ (and optionally media/) next to an executable.
# Runs on every build, not just when the executable relinks, so config/media
# edits never leave stale staged files behind.
function(undying_stage_runtime_files target_name)
    cmake_parse_arguments(ARG "WITH_MEDIA" "" "" ${ARGN})
    get_target_property(_is_bundle ${target_name} MACOSX_BUNDLE)
    if(_is_bundle)
        set(_stage_dest "$<TARGET_BUNDLE_CONTENT_DIR:${target_name}>/Resources")
    else()
        set(_stage_dest "$<TARGET_FILE_DIR:${target_name}>")
    endif()
    set(_stage_commands
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/config"
            "${_stage_dest}/config"
    )
    if(ARG_WITH_MEDIA)
        list(APPEND _stage_commands
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_SOURCE_DIR}/media"
                "${_stage_dest}/media"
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

if(UNDYING_BUILD_SERVER OR UNDYING_BUILD_CLIENT OR UNDYING_BUILD_TESTS)
    add_subdirectory(src/server)
endif()

if(UNDYING_BUILD_CLIENT)
    add_subdirectory(src/client)
endif()

if(UNDYING_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(PROJECT_IS_TOP_LEVEL)
    if(APPLE)
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/config"
            DESTINATION .
            COMPONENT runtime
        )
        if(UNDYING_BUILD_CLIENT)
            install(DIRECTORY "${CMAKE_SOURCE_DIR}/config"
                DESTINATION Undying.app/Contents/Resources
                COMPONENT runtime
            )
            install(DIRECTORY "${CMAKE_SOURCE_DIR}/media"
                DESTINATION Undying.app/Contents/Resources
                COMPONENT runtime
            )
        endif()
        set(UNDYING_CLIENT_ITCH_PATH "Undying.app")
    else()
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/config"
            DESTINATION .
            COMPONENT runtime
        )
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/media"
            DESTINATION .
            COMPONENT runtime
        )
        set(UNDYING_CLIENT_ITCH_PATH "undying_client${CMAKE_EXECUTABLE_SUFFIX}")
    endif()
    if(UNIX AND NOT APPLE)
        install(FILES "${CMAKE_SOURCE_DIR}/packaging/linux/com.undying.client.desktop"
            DESTINATION .
            COMPONENT runtime
        )
        install(PROGRAMS "${CMAKE_SOURCE_DIR}/packaging/linux/install-desktop-entry.sh"
            DESTINATION .
            COMPONENT runtime
        )
    endif()
    install(FILES "${CMAKE_SOURCE_DIR}/README.md"
        DESTINATION .
        COMPONENT runtime
    )
    configure_file(
        "${CMAKE_SOURCE_DIR}/packaging/itch.toml.in"
        "${CMAKE_BINARY_DIR}/packaging/.itch.toml"
        @ONLY
    )
    install(FILES "${CMAKE_BINARY_DIR}/packaging/.itch.toml"
        DESTINATION .
        COMPONENT runtime
    )

    set(CPACK_PACKAGE_NAME "undying")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
    if(WIN32 OR APPLE)
        set(CPACK_GENERATOR "ZIP")
    else()
        set(CPACK_GENERATOR "TGZ")
    endif()
    set(CPACK_STRIP_FILES TRUE)
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY TRUE)
    if(NOT CPACK_PACKAGE_FILE_NAME)
        string(TOLOWER "${CMAKE_SYSTEM_NAME}" _cpack_os)
        set(CPACK_PACKAGE_FILE_NAME "undying-${PROJECT_VERSION}-${_cpack_os}-${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    # Only package the 'runtime' component so vendored third-party install
    # rules (such as ENet's static library and headers) are excluded.
    set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};${PROJECT_NAME};runtime;/")
    if(WIN32)
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT runtime)
        include(InstallRequiredSystemLibraries)
    endif()
    include(CPack)
endif()
