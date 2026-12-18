add_library(undying_common STATIC
    content/ContentRegistry.cpp
    net/Protocol.cpp
    world/CampaignGenerator.cpp
    world/MapSpatial.cpp
)

add_library(Undying::Common ALIAS undying_common)

target_include_directories(undying_common PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(undying_common
    PUBLIC
        yaml-cpp::yaml-cpp
    PRIVATE
        undying_warnings
)
