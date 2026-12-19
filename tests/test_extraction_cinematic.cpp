#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "net/ExtractionCinematic.hpp"
#include "world/MapSpatial.hpp"

#include <cmath>
#include <vector>

using namespace undying;
using namespace undying::client;

namespace {

MapDef make_extraction_map() {
    MapDef map;
    map.id = "extraction_test";
    map.width = 3840.0f;
    map.road_y_min = 760.0f;
    map.road_y_max = 1060.0f;
    map.circular_wrap = false;
    return map;
}

ExtractionSoldierInput make_soldier(std::uint32_t id, Vec3 pos, bool was_downed = false, bool is_local = false) {
    ExtractionSoldierInput s;
    s.entity_id = id;
    s.pos = pos;
    s.half_w = 20.0f;
    s.half_d = 12.0f;
    s.height = 96.0f;
    s.walk_speed = 190.0f;
    s.sprint_speed = 310.0f;
    s.facing_right = true;
    s.was_downed = was_downed;
    s.is_local_player = is_local;
    return s;
}

ExtractionEnemyInput make_enemy(std::uint32_t id, Vec3 pos, float walk_speed = 85.0f) {
    ExtractionEnemyInput e;
    e.entity_id = id;
    e.pos = pos;
    e.vel_z = 0.0f;
    e.half_w = 18.0f;
    e.half_d = 11.0f;
    e.height = 92.0f;
    e.walk_speed = walk_speed;
    e.facing_right = true;
    return e;
}

} // namespace

TEST_CASE("ExtractionCinematic emits initial flare, flanking smoke pops, and downed ally revive",
          "[client][cinematic][extraction]") {
    const MapDef map = make_extraction_map();
    const float beacon_x = 3420.0f;
    const std::vector<ExtractionSoldierInput> soldiers{
        make_soldier(1, {3200.0f, 880.0f, 0.0f}, false, true),
        make_soldier(2, {3280.0f, 940.0f, 0.0f}, true, false),
    };

    ExtractionCinematic cinematic;
    cinematic.begin(map, 42u, beacon_x, soldiers, {});
    REQUIRE(cinematic.active());
    REQUIRE(cinematic.beacon_x() == Catch::Approx(beacon_x));
    REQUIRE(cinematic.exit_x() > beacon_x);

    const auto events = cinematic.drain_events();
    int flares = 0;
    int smokes = 0;
    int revives = 0;
    for (const auto& ev : events) {
        if (ev.kind == ExtractionEventKind::BeaconFlare) ++flares;
        if (ev.kind == ExtractionEventKind::SmokePop) ++smokes;
        if (ev.kind == ExtractionEventKind::SoldierRevived) ++revives;
    }
    REQUIRE(flares == 1);
    REQUIRE(smokes == 2);
    REQUIRE(revives == 1);
    REQUIRE(cinematic.drain_events().empty());
}

TEST_CASE("ExtractionCinematic airstrike barrage clears nearby horde while survivors retreat calmly",
          "[client][cinematic][extraction]") {
    const MapDef map = make_extraction_map();
    const float beacon_x = 3420.0f;
    const std::vector<ExtractionEnemyInput> enemies{
        make_enemy(10, {3160.0f, 910.0f, 0.0f}), // right in the barrage zone behind beacon
        make_enemy(11, {2950.0f, 920.0f, 0.0f}), // in the barrage zone
        make_enemy(12, {1200.0f, 910.0f, 0.0f}), // far outside barrage zone
    };

    ExtractionCinematic cinematic;
    cinematic.begin(map, 77u, beacon_x, {}, enemies);
    cinematic.drain_events();
    REQUIRE(cinematic.bombs().size() >= 3);
    REQUIRE(cinematic.bombs().size() <= 6);

    int impacts = 0;
    bool saw_spawned_midair = false;
    for (int i = 0; i < 160; ++i) {
        cinematic.update(0.05f);
        for (const auto& b : cinematic.bombs()) {
            if (b.spawned && !b.detonated && b.pos.z > 0.0f) {
                saw_spawned_midair = true;
            }
        }
        for (const auto& ev : cinematic.drain_events()) {
            if (ev.kind == ExtractionEventKind::BombImpact) {
                ++impacts;
            }
        }
    }

    REQUIRE(saw_spawned_midair);
    REQUIRE(impacts == static_cast<int>(cinematic.bombs().size()));

    for (const auto& b : cinematic.bombs()) {
        REQUIRE(b.detonated);
        REQUIRE(b.pos.z == Catch::Approx(0.0f));
    }

    const ExtractionEnemyState* near1 = cinematic.find_enemy(10);
    const ExtractionEnemyState* near2 = cinematic.find_enemy(11);
    const ExtractionEnemyState* far = cinematic.find_enemy(12);
    REQUIRE(near1 != nullptr);
    REQUIRE(near2 != nullptr);
    REQUIRE(far != nullptr);
    REQUIRE_FALSE(near1->alive);
    REQUIRE(near1->anim == ExtractionEnemyAnim::Dead);
    REQUIRE(near1->pos.x < 3160.0f); // knocked back away from beacon
    REQUIRE_FALSE(near2->alive);
    REQUIRE(near2->anim == ExtractionEnemyAnim::Dead);
    REQUIRE(far->alive);
    REQUIRE((far->anim == ExtractionEnemyAnim::Idle || far->anim == ExtractionEnemyAnim::Walk));
    REQUIRE(far->pos.x >= 48.0f);
    REQUIRE(far->pos.x <= map.width - 48.0f);
}

TEST_CASE("ExtractionCinematic rallies squad to obstacle-free slots, reloads, and marches out right",
          "[client][cinematic][extraction]") {
    MapDef map = make_extraction_map();
    const float beacon_x = 3420.0f;
    map.obstacles.push_back({"wheels", beacon_x - 70.0f, 880.0f, 58.0f, 16.0f, true});
    map.obstacles.push_back({"barricade", 3560.0f, 900.0f, 40.0f, 18.0f, true});

    const std::vector<ExtractionSoldierInput> soldiers{
        make_soldier(1, {beacon_x - 240.0f, 880.0f, 0.0f}, false, true),
        make_soldier(2, {beacon_x - 35.0f, 960.0f, 0.0f}, false, false),
    };

    ExtractionCinematic cinematic;
    cinematic.begin(map, 101u, beacon_x, soldiers, {});

    for (const auto& s : cinematic.soldiers()) {
        REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{s.rally_slot, s.half_w, s.half_d, s.height}));
    }

    bool saw_reload = false;
    bool saw_march = false;
    for (int i = 0; i < 400; ++i) {
        cinematic.update(0.05f);
        for (const auto& s : cinematic.soldiers()) {
            if (s.phase == ExtractionSoldierPhase::Reload && s.anim == ExtractionSoldierAnim::Reload) {
                saw_reload = true;
            }
            if (s.phase == ExtractionSoldierPhase::ExtractMarch && s.anim == ExtractionSoldierAnim::Walk) {
                saw_march = true;
            }
        }
    }

    REQUIRE(saw_reload);
    REQUIRE(saw_march);
    for (const auto& s : cinematic.soldiers()) {
        REQUIRE(s.phase == ExtractionSoldierPhase::Extracted);
        REQUIRE(s.pos.x == Catch::Approx(cinematic.exit_x()));
    }
}

TEST_CASE("ExtractionCinematic camera_target frames barrage then pans right and reset clears state",
          "[client][cinematic][extraction]") {
    const MapDef map = make_extraction_map();
    const float beacon_x = 3420.0f;

    ExtractionCinematic cinematic;
    cinematic.begin(map, 999u, beacon_x, {make_soldier(1, {3350.0f, 900.0f, 0.0f}, false, true)}, {});

    const Vec3 t0 = cinematic.camera_target();
    REQUIRE(t0.x == Catch::Approx(beacon_x - 220.0f));
    REQUIRE(t0.y >= map.road_y_min);
    REQUIRE(t0.y <= map.road_y_max);

    for (int i = 0; i < 250; ++i) {
        cinematic.update(0.05f);
    }
    const Vec3 t_end = cinematic.camera_target();
    REQUIRE(t_end.x == Catch::Approx(beacon_x));

    cinematic.reset();
    REQUIRE_FALSE(cinematic.active());
    REQUIRE(cinematic.elapsed_sec() == Catch::Approx(0.0f));
    REQUIRE(cinematic.soldiers().empty());
    REQUIRE(cinematic.enemies().empty());
    REQUIRE(cinematic.bombs().empty());
    REQUIRE(cinematic.drain_events().empty());
}
