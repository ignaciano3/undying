add_executable(undying_tests
    test_math_and_collision.cpp
    test_stat_block.cpp
    test_content_registry.cpp
    test_protocol.cpp
    test_combat_and_director.cpp
    test_campaign_and_persistence.cpp
    test_bots_pause_pickups.cpp
    test_ai_decoupling.cpp
    test_defeat_cinematic.cpp
    test_extraction_cinematic.cpp
    test_zone_clear_cinematic.cpp
    ../src/client/net/DefeatCinematic.cpp
    ../src/client/net/ExtractionCinematic.cpp
    ../src/client/net/ZoneClearCinematic.cpp
    ../src/client/net/LocalIp.cpp
    ../src/client/render/Camera25D.cpp
)

target_include_directories(undying_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/src/client"
)

target_link_libraries(undying_tests
    PRIVATE
        Undying::Common
        Undying::ServerLib
        ENet::ENet
        Catch2::Catch2WithMain
        undying_warnings
)

target_compile_definitions(undying_tests PRIVATE
    UNDYING_TEST_CONFIG_DIR="${CMAKE_SOURCE_DIR}/config"
)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/vendor/Catch2/extras")
include(Catch)
catch_discover_tests(undying_tests)
