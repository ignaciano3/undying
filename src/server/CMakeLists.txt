add_library(undying_server_lib STATIC
    AIDirector.cpp
    LeaderboardStore.cpp
    MatchRoom.cpp
    MatchSpawner.cpp
    GameServer.cpp
    ai/Navigation.cpp
    ai/SoldierAI.cpp
    ai/EnemyAI.cpp
)

add_library(Undying::ServerLib ALIAS undying_server_lib)

target_include_directories(undying_server_lib PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(undying_server_lib
    PUBLIC
        Undying::Common
        ENet::ENet
    PRIVATE
        undying_warnings
)

if(UNDYING_BUILD_SERVER)
    add_executable(undying_server
        main.cpp
    )

    target_link_libraries(undying_server
        PRIVATE
            Undying::ServerLib
            undying_warnings
    )

    undying_stage_runtime_files(undying_server)

    install(TARGETS undying_server
        RUNTIME DESTINATION .
        COMPONENT runtime
    )
endif()
