#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "content/ContentRegistry.hpp"
#include "math/Projection25D.hpp"
#include "math/Vec3.hpp"
#include "render/Camera25D.hpp"
#include "world/MapSpatial.hpp"

#include <cmath>

using namespace undying;

TEST_CASE("2.5D depth alignment matches horizontal hit rules", "[math][collision]") {
    const FootprintBox soldier{{300.0f, 500.0f, 0.0f}, 20.0f, 12.0f, 96.0f};

    SECTION("Directly aligned entities can shoot each other without colliding") {
        const FootprintBox infected{{120.0f, 500.0f, 0.0f}, 18.0f, 11.0f, 92.0f};
        REQUIRE(soldier.aligned_in_depth(infected));
        REQUIRE_FALSE(soldier.collides_with(infected));
    }

    SECTION("Partially overlapping depth bands are still aligned") {
        const FootprintBox infected{{120.0f, 518.0f, 0.0f}, 18.0f, 11.0f, 92.0f};
        REQUIRE(soldier.aligned_in_depth(infected));
    }

    SECTION("Entities separated on Y axis are not aligned") {
        const FootprintBox infected{{120.0f, 460.0f, 0.0f}, 18.0f, 11.0f, 92.0f};
        REQUIRE_FALSE(soldier.aligned_in_depth(infected));
    }

    SECTION("Entities occupying the same ground footprint collide") {
        const FootprintBox infected{{310.0f, 505.0f, 0.0f}, 18.0f, 11.0f, 92.0f};
        REQUIRE(soldier.collides_with(infected));
    }

    SECTION("Airborne leaping Jumper clears ground crater/entity when z exceeds obstacle height") {
        const FootprintBox crater{{300.0f, 500.0f, 0.0f}, 50.0f, 20.0f, 10.0f};
        const FootprintBox leaping_jumper{{300.0f, 500.0f, 25.0f}, 18.0f, 11.0f, 88.0f};
        REQUIRE_FALSE(leaping_jumper.collides_with(crater));
    }
}

TEST_CASE("Foreshortened elliptical AoE check", "[math][collision]") {
    const FootprintBox target_inside{{150.0f, 515.0f, 0.0f}, 18.0f, 11.0f, 92.0f};
    const FootprintBox target_outside_y{{100.0f, 560.0f, 0.0f}, 18.0f, 11.0f, 92.0f};

    REQUIRE(target_inside.within_elliptical_aoe(100.0f, 500.0f, 80.0f, 35.0f));
    REQUIRE_FALSE(target_outside_y.within_elliptical_aoe(100.0f, 500.0f, 80.0f, 35.0f));
}

TEST_CASE("Circular-buffer wrap helpers", "[math][wrap]") {
    REQUIRE(wrap_x(-10.0f, 1000.0f) == Catch::Approx(990.0f));
    REQUIRE(wrap_x(1025.0f, 1000.0f) == Catch::Approx(25.0f));
    REQUIRE(wrapped_delta_x(990.0f, 15.0f, 1000.0f) == Catch::Approx(25.0f));
    REQUIRE(wrapped_delta_x(15.0f, 990.0f, 1000.0f) == Catch::Approx(-25.0f));
}

TEST_CASE("2.5D projection, depth scaling, and shadow height response", "[math][25d]") {
    const DepthBand band{905.0f, 1055.0f, 0.84f, 1.14f};

    REQUIRE(band.depth_scale(905.0f) == Catch::Approx(0.84f));
    REQUIRE(band.depth_scale(1055.0f) == Catch::Approx(1.14f));
    REQUIRE(band.depth_scale(980.0f) == Catch::Approx(0.99f));

    // Jumping upward (z > 0) shifts screenY upward while ground shadow stays smaller/softer
    const ScreenPoint grounded = project_world_to_virtual({500.0f, 980.0f, 0.0f}, 100.0f);
    const ScreenPoint airborne = project_world_to_virtual({500.0f, 980.0f, 120.0f}, 100.0f);
    const ScreenPoint panned_y = project_world_to_virtual({500.0f, 980.0f, 0.0f}, 100.0f, -40.0f);
    REQUIRE(grounded.x == Catch::Approx(400.0f));
    REQUIRE(grounded.y == Catch::Approx(980.0f));
    REQUIRE(airborne.y == Catch::Approx(860.0f));
    REQUIRE(panned_y.y == Catch::Approx(1020.0f));

    REQUIRE(DepthBand::shadow_height_scale(0.0f) == Catch::Approx(1.0f));
    REQUIRE(DepthBand::shadow_height_scale(150.0f) < 1.0f);
    REQUIRE(DepthBand::shadow_height_alpha(150.0f) < 1.0f);
}

TEST_CASE("MapSpatial shared helpers handle wrapping, obstacle collision, and prefer_up clear spawns",
          "[math][world][spatial]") {
    MapDef map;
    map.width = 2000.0f;
    map.road_y_min = 400.0f;
    map.road_y_max = 600.0f;
    map.circular_wrap = true;
    map.obstacles.push_back({"barricade", 500.0f, 520.0f, 40.0f, 20.0f, true});

    REQUIRE(map_delta_x(map, 100.0f, 1900.0f) == Catch::Approx(-200.0f));
    map.circular_wrap = false;
    REQUIRE(map_delta_x(map, 100.0f, 1900.0f) == Catch::Approx(1800.0f));

    const FootprintBox blocked{Vec3{500.0f, 520.0f, 0.0f}, 20.0f, 12.0f, 96.0f};
    REQUIRE(find_blocking_obstacle(map, blocked) != nullptr);
    REQUIRE(collides_any_obstacle(map, blocked));

    // Desired Y > road midpoint (500): prefer_up searches upward (smaller Y) first
    const Vec3 clear_up = find_clear_spawn(map, Vec3{500.0f, 520.0f, 0.0f}, 20.0f, 12.0f, 96.0f);
    REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{clear_up, 20.0f, 12.0f, 96.0f}));
    REQUIRE(clear_up.y < 520.0f);
}

TEST_CASE("Camera25D trauma caps gunfire barrage with diminishing returns and decays smoothly", "[client][camera]") {
    undying::client::Camera25D cam;

    // Diminishing returns: a second immediate call adds strictly less trauma than the first
    cam.add_trauma(0.16f, 0.32f);
    const float first_delta = cam.trauma;
    REQUIRE(first_delta == Catch::Approx(0.16f));

    cam.add_trauma(0.16f, 0.32f);
    const float second_delta = cam.trauma - first_delta;
    REQUIRE(second_delta > 0.0f);
    REQUIRE(second_delta < first_delta);

    // Sustained rapid gunfire barrage never exceeds the gunfire cap
    for (int i = 0; i < 25; ++i) {
        cam.add_trauma(0.16f, 0.32f);
        REQUIRE(cam.trauma <= 0.32f + 1e-5f);
        cam.update_shake(1.0f / 60.0f);
        REQUIRE(std::abs(cam.shake_offset_x) <= 2.0f);
        REQUIRE(std::abs(cam.shake_offset_y) <= 1.5f);
    }

    // Gunfire calls while a larger explosion shake is active neither increase nor lower trauma
    cam.trauma = 0.65f;
    cam.add_trauma(0.16f, 0.32f);
    REQUIRE(cam.trauma == Catch::Approx(0.65f));

    // Smooth decay back to zero
    for (int i = 0; i < 60; ++i) {
        cam.update_shake(1.0f / 60.0f);
    }
    REQUIRE(cam.trauma == Catch::Approx(0.0f));
    REQUIRE(cam.shake_offset_x == Catch::Approx(0.0f));
    REQUIRE(cam.shake_offset_y == Catch::Approx(0.0f));
}

TEST_CASE("Camera25D vertical follow anchors expanded road band inside the 1080p viewport", "[client][camera]") {
    undying::client::Camera25D cam;
    REQUIRE(cam.road_y_min == Catch::Approx(760.0f));
    REQUIRE(cam.road_y_max == Catch::Approx(1110.0f));

    REQUIRE(cam.desired_y_for(cam.road_y_min) == Catch::Approx(-80.0f));
    const float bottom_cam_y = cam.desired_y_for(cam.road_y_max);
    REQUIRE(bottom_cam_y == Catch::Approx(50.0f));
    REQUIRE((cam.road_y_max - bottom_cam_y) == Catch::Approx(1060.0f));

    cam.vertical_follow_enabled = false;
    REQUIRE(cam.desired_y_for(cam.road_y_min) == Catch::Approx(0.0f));
    REQUIRE(cam.desired_y_for(cam.road_y_max) == Catch::Approx(0.0f));
}

TEST_CASE("repeat_map_horizontally tiles maps with mirrored odd tiles and preserves walkability",
          "[math][world][spatial]") {
    MapDef base;
    base.width = 1000.0f;
    base.road_y_min = 760.0f;
    base.road_y_max = 1060.0f;
    base.obstacles.push_back({"crater1", 200.0f, 900.0f, 50.0f, 16.0f, false});
    base.obstacles.push_back({"crater2", 750.0f, 820.0f, 40.0f, 15.0f, true});

    SECTION("repeats <= 1 leaves width and obstacles unchanged") {
        const MapDef r1 = repeat_map_horizontally(base, 1);
        const MapDef r0 = repeat_map_horizontally(base, 0);
        const MapDef rneg = repeat_map_horizontally(base, -2);
        for (const MapDef* m : {&r1, &r0, &rneg}) {
            REQUIRE(m->width == Catch::Approx(base.width));
            REQUIRE(m->obstacles.size() == base.obstacles.size());
            REQUIRE(m->obstacles[0].x == Catch::Approx(200.0f));
            REQUIRE(m->obstacles[1].x == Catch::Approx(750.0f));
        }
    }

    SECTION("repeats == 3 triples width and mirrors odd tile obstacles") {
        const MapDef r3 = repeat_map_horizontally(base, 3);
        REQUIRE(r3.width == Catch::Approx(3000.0f));
        REQUIRE(r3.obstacles.size() == 6);

        // Tile 0: unchanged
        REQUIRE(r3.obstacles[0].x == Catch::Approx(200.0f));
        REQUIRE(r3.obstacles[1].x == Catch::Approx(750.0f));
        // Tile 1: mirrored within [1000, 2000]
        REQUIRE(r3.obstacles[2].x == Catch::Approx(1000.0f + (1000.0f - 200.0f)));
        REQUIRE(r3.obstacles[3].x == Catch::Approx(1000.0f + (1000.0f - 750.0f)));
        // Tile 2: shifted by 2 * width
        REQUIRE(r3.obstacles[4].x == Catch::Approx(2200.0f));
        REQUIRE(r3.obstacles[5].x == Catch::Approx(2750.0f));
    }

    SECTION("repeated war_street_arena preserves walkable gap") {
        ContentRegistry registry;
        REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
        const MapDef* street = registry.find_map("war_street_arena");
        REQUIRE(street != nullptr);
        const MapDef repeated = repeat_map_horizontally(*street, registry.gameplay_config().survival_map_repeats);
        REQUIRE(repeated.width == Catch::Approx(street->width * registry.gameplay_config().survival_map_repeats));
        REQUIRE(largest_walkable_gap(repeated.width, repeated.road_y_min, repeated.road_y_max, repeated.obstacles) >=
                50.0f);
    }
}
