# All third-party dependencies are built directly from vendored git submodules
# so the project compiles and runs portably on any machine.

set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build vendored dependencies statically" FORCE)

# ---------------------------------------------------------------------------
# yaml-cpp
# ---------------------------------------------------------------------------
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
set(YAML_MSVC_SHARED_RT ON CACHE BOOL "" FORCE)
add_subdirectory(yaml-cpp EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# ENet (reliable/unreliable UDP networking)
# ---------------------------------------------------------------------------
add_subdirectory(enet EXCLUDE_FROM_ALL)
target_include_directories(enet PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/enet/include")
if(NOT TARGET ENet::ENet)
    add_library(ENet::ENet ALIAS enet)
endif()

# ---------------------------------------------------------------------------
# SDL3 + SDL3_mixer + SDL3_ttf + Dear ImGui (client only)
# ---------------------------------------------------------------------------
if(UNDYING_BUILD_CLIENT)
    # SDL3
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    add_subdirectory(SDL EXCLUDE_FROM_ALL)

    # SDL3_mixer (self-contained built-in decoders: WAV, MP3/dr_mp3, OGG/stb_vorbis, FLAC/dr_flac)
    set(SDLMIXER_VENDORED OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_DEPS_SHARED OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_INSTALL OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_TESTS OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_WAVE ON CACHE BOOL "" FORCE)
    set(SDLMIXER_MP3 ON CACHE BOOL "" FORCE)
    set(SDLMIXER_MP3_DRMP3 ON CACHE BOOL "" FORCE)
    set(SDLMIXER_MP3_MPG123 OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_FLAC ON CACHE BOOL "" FORCE)
    set(SDLMIXER_FLAC_DRFLAC ON CACHE BOOL "" FORCE)
    set(SDLMIXER_FLAC_LIBFLAC OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_VORBIS_STB ON CACHE BOOL "" FORCE)
    set(SDLMIXER_VORBIS_VORBISFILE OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_VORBIS_TREMOR OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_OPUS OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_GME OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_MOD OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_MIDI OFF CACHE BOOL "" FORCE)
    set(SDLMIXER_WAVPACK OFF CACHE BOOL "" FORCE)
    add_subdirectory(SDL_mixer EXCLUDE_FROM_ALL)

    # SDL3_ttf (uses vendored FreeType under vendor/SDL_ttf/external/freetype)
    set(SDLTTF_VENDORED ON CACHE BOOL "" FORCE)
    set(SDLTTF_HARFBUZZ OFF CACHE BOOL "" FORCE)
    set(SDLTTF_PLUTOSVG OFF CACHE BOOL "" FORCE)
    set(SDLTTF_SAMPLES OFF CACHE BOOL "" FORCE)
    set(SDLTTF_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory(SDL_ttf EXCLUDE_FROM_ALL)

    # Dear ImGui (SDL3 + SDLRenderer3 backends)
    add_library(imgui STATIC
        imgui/imgui.cpp
        imgui/imgui_demo.cpp
        imgui/imgui_draw.cpp
        imgui/imgui_tables.cpp
        imgui/imgui_widgets.cpp
        imgui/backends/imgui_impl_sdl3.cpp
        imgui/backends/imgui_impl_sdlrenderer3.cpp
    )
    target_include_directories(imgui PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/imgui"
        "${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends"
    )
    target_link_libraries(imgui PUBLIC SDL3::SDL3)
    add_library(ImGui::ImGui ALIAS imgui)
endif()

# ---------------------------------------------------------------------------
# Catch2 (automated tests)
# ---------------------------------------------------------------------------
if(UNDYING_BUILD_TESTS)
    set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
    add_subdirectory(Catch2 EXCLUDE_FROM_ALL)
endif()
