add_executable(undying_client
    main.cpp
    audio/AudioManager.cpp
    net/DefeatCinematic.cpp
    net/ExtractionCinematic.cpp
    net/ZoneClearCinematic.cpp
    net/LocalIp.cpp
    net/NetworkClient.cpp
    net/MultiplayerScene.cpp
    render/TextureCache.cpp
    render/SpriteSheet.cpp
    render/Camera25D.cpp
    render/Renderer25D.cpp
    render/SceneVisuals.cpp
    sandbox/SandboxScene.cpp
    ui/LeaderboardUi.cpp
    ui/MenuBackdrop.cpp
    ui/MenuScreens.cpp
    ui/MatchHud.cpp
)

target_include_directories(undying_client PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(undying_client
    PRIVATE
        Undying::Common
        Undying::ServerLib
        ENet::ENet
        SDL3::SDL3
        SDL3_mixer::SDL3_mixer
        SDL3_ttf::SDL3_ttf
        ImGui::ImGui
        undying_warnings
)

target_compile_definitions(undying_client PRIVATE
    UNDYING_VERSION_STRING="${PROJECT_VERSION}"
)

if(APPLE)
    set(UNDYING_MACOS_ICON "${CMAKE_SOURCE_DIR}/packaging/macos/undying.icns")
    target_sources(undying_client PRIVATE "${UNDYING_MACOS_ICON}")
    set_source_files_properties("${UNDYING_MACOS_ICON}" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    set_target_properties(undying_client PROPERTIES
        MACOSX_BUNDLE TRUE
        OUTPUT_NAME "Undying"
        MACOSX_BUNDLE_BUNDLE_NAME "Undying"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.undying.client"
        MACOSX_BUNDLE_ICON_FILE "undying.icns"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/packaging/macos/Info.plist.in"
    )
endif()

if(WIN32)
    target_sources(undying_client PRIVATE
        "${CMAKE_SOURCE_DIR}/packaging/windows/undying.rc"
    )
    set_target_properties(undying_client PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

undying_stage_runtime_files(undying_client WITH_MEDIA)

install(TARGETS undying_client
    BUNDLE DESTINATION .
    COMPONENT runtime
    RUNTIME DESTINATION .
    COMPONENT runtime
)
