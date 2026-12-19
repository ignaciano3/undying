#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "net/DefeatCinematic.hpp"
#include "world/MapSpatial.hpp"

#include <cmath>
#include <vector>

using namespace undying;
using namespace undying::client;

namespace {

MapDef make_cinematic_map(bool circular = false) {
    MapDef map;
    map.id = "cinematic_test";
    map.width = 2400.0f;
    map.road_y_min = 760.0f;
    map.road_y_max = 1060.0f;
    map.circular_wrap = circular;
    return map;
}

DefeatEnemyInput make_enemy(std::uint32_t id, Vec3 pos, bool dedicated_eat = true, bool prefers_still = false,
                            float walk_speed = 85.0f) {
    DefeatEnemyInput e;
    e.entity_id = id;
    e.pos = pos;
    e.vel_z = 0.0f;
    e.half_w = 18.0f;
    e.half_d = 11.0f;
    e.height = 92.0f;
    e.walk_speed = walk_speed;
    e.facing_right = true;
    e.has_dedicated_eat_clip = dedicated_eat;
    e.prefers_still = prefers_still;
    return e;
}

} // namespace

TEST_CASE("DefeatCinematic assigns closest zombies to surround and eat corpse while others wander or stay still",
          "[client][cinematic]") {
    MapDef map = make_cinematic_map(false);
    map.obstacles.push_back({"barricade", 950.0f, 920.0f, 22.0f, 18.0f, true});

    const std::vector<DefeatCorpseInput> corpses{
        {1, 10, {1000.0f, 920.0f, 0.0f}, true, true},
    };

    std::vector<DefeatEnemyInput> enemies;
    // 5 close zombies (exceeds kMaxFeastersPerCorpse = 4)
    enemies.push_back(make_enemy(101, {860.0f, 918.0f, 0.0f}));
    enemies.push_back(make_enemy(102, {1140.0f, 922.0f, 0.0f}));
    enemies.push_back(make_enemy(103, {960.0f, 880.0f, 0.0f}));
    enemies.push_back(make_enemy(104, {1040.0f, 960.0f, 0.0f}));
    enemies.push_back(make_enemy(105, {1220.0f, 910.0f, 0.0f}));
    // 3 far zombies outside kFeastEngageRadius
    enemies.push_back(make_enemy(201, {1750.0f, 840.0f, 0.0f}));
    enemies.push_back(make_enemy(202, {320.0f, 980.0f, 0.0f}));
    enemies.push_back(make_enemy(203, {1950.0f, 960.0f, 0.0f}));

    DefeatCinematic cinematic;
    cinematic.begin(map, 42u, corpses, enemies);
    REQUIRE(cinematic.active());

    int initial_feasters = 0;
    int initial_non_feasters = 0;
    for (const auto& e : cinematic.enemies()) {
        if (e.role == CinematicEnemyRole::ApproachCorpse || e.role == CinematicEnemyRole::Eating) {
            ++initial_feasters;
            // Assigned slots never overlap static obstacles
            REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{e.target_slot, e.half_w, e.half_d, e.height}));
        } else {
            ++initial_non_feasters;
            REQUIRE((e.role == CinematicEnemyRole::Wander || e.role == CinematicEnemyRole::StayStill));
        }
    }
    REQUIRE(initial_feasters == static_cast<int>(DefeatCinematic::kMaxFeastersPerCorpse));
    REQUIRE(initial_non_feasters == 4);

    // Advance simulation long enough for all feasters to arrive and settle
    for (int i = 0; i < 400; ++i) {
        cinematic.update(0.05f);
    }

    int eating_count = 0;
    for (const auto& e : cinematic.enemies()) {
        REQUIRE(e.role != CinematicEnemyRole::ApproachCorpse);
        REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{e.pos, e.half_w, e.half_d, e.height}));
        if (e.role == CinematicEnemyRole::Eating) {
            ++eating_count;
            REQUIRE(e.anim == CinematicAnimKind::Eat);
            // Must face toward the corpse
            const float cdx = map_delta_x(map, e.pos.x, e.corpse_pos.x);
            if (std::abs(cdx) > 1.0f) {
                REQUIRE(e.facing_right == (cdx >= 0.0f));
            }
        }
    }
    REQUIRE(eating_count == static_cast<int>(DefeatCinematic::kMaxFeastersPerCorpse));
}

TEST_CASE("DefeatCinematic prioritizes dedicated eat clips and alternates Attack/Idle for non-dedicated specials",
          "[client][cinematic]") {
    const MapDef map = make_cinematic_map(false);
    const std::vector<DefeatCorpseInput> corpses{
        {1, 10, {1000.0f, 920.0f, 0.0f}, true, true},
    };

    // Put 4 non-dedicated specials slightly closer than 1 dedicated Zombie/Jumper within the 45px score bonus
    std::vector<DefeatEnemyInput> enemies;
    enemies.push_back(make_enemy(10, {910.0f, 920.0f, 0.0f}, false, true, 75.0f));   // dist 90, score 90
    enemies.push_back(make_enemy(11, {1090.0f, 920.0f, 0.0f}, false, false, 95.0f)); // dist 90, score 90
    enemies.push_back(make_enemy(12, {905.0f, 920.0f, 0.0f}, false, false, 100.0f)); // dist 95, score 95
    enemies.push_back(make_enemy(13, {1105.0f, 920.0f, 0.0f}, false, false, 95.0f)); // dist 105, score 105
    enemies.push_back(make_enemy(14, {870.0f, 920.0f, 0.0f}, true, false, 85.0f));   // dist 130, score 85 (wins!)

    DefeatCinematic cinematic;
    cinematic.begin(map, 7u, corpses, enemies);

    const DefeatEnemyState* dedicated = cinematic.find_enemy(14);
    REQUIRE(dedicated != nullptr);
    REQUIRE((dedicated->role == CinematicEnemyRole::ApproachCorpse || dedicated->role == CinematicEnemyRole::Eating));

    // Advance until all feasters eat, then track whether non-dedicated feaster #10 alternates Eat and EatPauseIdle
    bool saw_eat = false;
    bool saw_pause_idle = false;
    for (int i = 0; i < 300; ++i) {
        cinematic.update(0.05f);
        const DefeatEnemyState* sp = cinematic.find_enemy(10);
        if (sp && sp->role == CinematicEnemyRole::Eating) {
            if (sp->anim == CinematicAnimKind::Eat) saw_eat = true;
            if (sp->anim == CinematicAnimKind::EatPauseIdle) saw_pause_idle = true;
        }
    }
    REQUIRE(saw_eat);
    REQUIRE(saw_pause_idle);
}

TEST_CASE("DefeatCinematic uses fallback feast radius when no enemy is within immediate engage radius",
          "[client][cinematic]") {
    const MapDef map = make_cinematic_map(false);
    const std::vector<DefeatCorpseInput> corpses{
        {1, 10, {1000.0f, 920.0f, 0.0f}, true, true},
    };

    const std::vector<DefeatEnemyInput> enemies{
        make_enemy(1, {1500.0f, 920.0f, 0.0f}), // 500px away (inside fallback 760)
        make_enemy(2, {480.0f, 920.0f, 0.0f}),  // 520px away (inside fallback 760)
        make_enemy(3, {1600.0f, 920.0f, 0.0f}), // 600px away (exceeds fallback max 2)
        make_enemy(4, {2200.0f, 920.0f, 0.0f}), // 1200px away (outside fallback 760)
    };

    DefeatCinematic cinematic;
    cinematic.begin(map, 123u, corpses, enemies);

    int feasters = 0;
    for (const auto& e : cinematic.enemies()) {
        if (e.role == CinematicEnemyRole::ApproachCorpse || e.role == CinematicEnemyRole::Eating) {
            ++feasters;
        }
    }
    REQUIRE(feasters == static_cast<int>(DefeatCinematic::kFallbackMaxFeasters));
    REQUIRE(cinematic.find_enemy(1)->role == CinematicEnemyRole::ApproachCorpse);
    REQUIRE(cinematic.find_enemy(2)->role == CinematicEnemyRole::ApproachCorpse);
    REQUIRE((cinematic.find_enemy(3)->role == CinematicEnemyRole::Wander ||
             cinematic.find_enemy(3)->role == CinematicEnemyRole::StayStill));
    REQUIRE((cinematic.find_enemy(4)->role == CinematicEnemyRole::Wander ||
             cinematic.find_enemy(4)->role == CinematicEnemyRole::StayStill));
}

TEST_CASE("DefeatCinematic keeps wandering enemies in bounds and lands airborne enemies cleanly",
          "[client][cinematic]") {
    MapDef map = make_cinematic_map(false);
    map.obstacles.push_back({"crate", 1600.0f, 900.0f, 50.0f, 25.0f, true});

    const std::vector<DefeatCorpseInput> corpses{
        {1, 10, {400.0f, 920.0f, 0.0f}, true, true},
    };

    std::vector<DefeatEnemyInput> enemies;
    DefeatEnemyInput airborne = make_enemy(1, {448.0f, 928.0f, 120.0f}, true, false, 120.0f);
    airborne.vel_z = 80.0f;
    enemies.push_back(airborne);
    // Distant enemies that strictly wander or stay still
    enemies.push_back(make_enemy(2, {1500.0f, 775.0f, 0.0f}, true, false, 85.0f));
    enemies.push_back(make_enemy(3, {1720.0f, 1045.0f, 0.0f}, true, false, 85.0f));
    enemies.push_back(make_enemy(4, {2320.0f, 910.0f, 0.0f}, true, false, 85.0f));
    enemies.push_back(make_enemy(5, {1800.0f, 890.0f, 0.0f}, true, false, 85.0f));

    DefeatCinematic cinematic;
    cinematic.begin(map, 99u, corpses, enemies);

    bool saw_wander = false;
    bool saw_still = false;
    for (int i = 0; i < 400; ++i) {
        cinematic.update(0.05f);
        for (const auto& e : cinematic.enemies()) {
            REQUIRE(e.pos.x >= 48.0f);
            REQUIRE(e.pos.x <= map.width - 48.0f);
            REQUIRE(e.pos.y >= map.road_y_min + 8.0f);
            REQUIRE(e.pos.y <= map.road_y_max - 12.0f);
            REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{e.pos, e.half_w, e.half_d, e.height}));
            if (e.entity_id != 1) {
                if (e.role == CinematicEnemyRole::Wander) saw_wander = true;
                if (e.role == CinematicEnemyRole::StayStill) saw_still = true;
            }
        }
    }

    const DefeatEnemyState* landed = cinematic.find_enemy(1);
    REQUIRE(landed != nullptr);
    REQUIRE(landed->pos.z == Catch::Approx(0.0f));
    REQUIRE(landed->vel_z == Catch::Approx(0.0f));
    REQUIRE(saw_wander);
    REQUIRE(saw_still);
}

TEST_CASE("DefeatCinematic camera_target centers on local corpse, pans gently, and resets cleanly",
          "[client][cinematic]") {
    const MapDef map = make_cinematic_map(false);
    const std::vector<DefeatCorpseInput> corpses{
        {1, 1, {300.0f, 900.0f, 0.0f}, false, true},
        {2, 2, {1200.0f, 950.0f, 0.0f}, true, true},
    };

    DefeatCinematic cinematic;
    cinematic.begin(map, 555u, corpses, {});
    REQUIRE(cinematic.active());
    REQUIRE(cinematic.has_focal_point());
    REQUIRE(cinematic.focal_point().x == Catch::Approx(1200.0f));

    const Vec3 t0 = cinematic.camera_target();
    REQUIRE(t0.x == Catch::Approx(1200.0f));

    for (int i = 0; i < 400; ++i) {
        cinematic.update(0.05f);
        const Vec3 target = cinematic.camera_target();
        REQUIRE(std::abs(target.x - 1200.0f) <= 165.1f);
        REQUIRE(target.y >= map.road_y_min);
        REQUIRE(target.y <= map.road_y_max);
    }

    cinematic.reset();
    REQUIRE_FALSE(cinematic.active());
    REQUIRE_FALSE(cinematic.has_focal_point());
    REQUIRE(cinematic.elapsed_sec() == Catch::Approx(0.0f));
    REQUIRE(cinematic.enemies().empty());
}
