#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "net/ZoneClearCinematic.hpp"
#include "world/MapSpatial.hpp"

#include <cmath>
#include <vector>

using namespace undying;
using namespace undying::client;

namespace {

MapDef make_zone_clear_map(bool circular = false) {
    MapDef map;
    map.id = "zone_clear_test";
    map.width = 2880.0f;
    map.road_y_min = 760.0f;
    map.road_y_max = 1060.0f;
    map.circular_wrap = circular;
    return map;
}

ZoneClearSoldierInput make_soldier(std::uint32_t id, Vec3 pos, bool was_downed = false, bool is_local = false) {
    ZoneClearSoldierInput s;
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

} // namespace

TEST_CASE("ZoneClearCinematic emits flare and downed ally revive and picks obstacle-free rally slots",
          "[client][cinematic][zone_clear]") {
    MapDef map = make_zone_clear_map(false);
    map.obstacles.push_back({"wheels", 1032.0f, 920.0f, 58.0f, 16.0f, true});

    const std::vector<ZoneClearSoldierInput> soldiers{
        make_soldier(1, {1000.0f, 920.0f, 0.0f}, false, true),
        make_soldier(2, {820.0f, 950.0f, 0.0f}, true, false),
        make_soldier(3, {1180.0f, 880.0f, 0.0f}, false, false),
    };

    ZoneClearCinematic cinematic;
    cinematic.begin(map, 42u, soldiers);
    REQUIRE(cinematic.active());
    REQUIRE(cinematic.patrol_dir() == Catch::Approx(1.0f));

    for (const auto& s : cinematic.soldiers()) {
        REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{s.rally_slot, s.half_w, s.half_d, s.height}));
    }

    int flares = 0;
    int revives = 0;
    for (const auto& ev : cinematic.drain_events()) {
        if (ev.kind == ZoneClearEventKind::ZoneClearedFlare) ++flares;
        if (ev.kind == ZoneClearEventKind::SoldierRevived) ++revives;
    }
    REQUIRE(flares == 1);
    REQUIRE(revives == 1);
}

TEST_CASE("ZoneClearCinematic runs Regroup -> Reload -> HoldFormation -> VictoryPatrol -> PatrolPause lifecycle",
          "[client][cinematic][zone_clear]") {
    MapDef map = make_zone_clear_map(false);
    map.obstacles.push_back({"barricade", 1250.0f, 910.0f, 40.0f, 18.0f, true});

    const std::vector<ZoneClearSoldierInput> soldiers{
        make_soldier(1, {900.0f, 910.0f, 0.0f}, false, true),
        make_soldier(2, {680.0f, 950.0f, 0.0f}, false, false),
    };

    ZoneClearCinematic cinematic;
    cinematic.begin(map, 77u, soldiers);

    bool saw_regroup = false;
    bool saw_reload = false;
    bool saw_hold = false;
    bool saw_patrol = false;
    bool saw_pause = false;
    bool saw_resume_patrol = false;
    int reload_clicks = 0;

    auto count_events = [&]() {
        for (const auto& ev : cinematic.drain_events()) {
            if (ev.kind == ZoneClearEventKind::ReloadClick) ++reload_clicks;
        }
    };
    count_events();

    for (int i = 0; i < 420; ++i) {
        cinematic.update(0.05f);
        count_events();
        for (const auto& s : cinematic.soldiers()) {
            REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{s.pos, s.half_w, s.half_d, s.height}));
            if (s.phase == ZoneClearSoldierPhase::Regroup) saw_regroup = true;
            if (s.phase == ZoneClearSoldierPhase::Reload && s.anim == ZoneClearSoldierAnim::Reload) saw_reload = true;
            if (s.phase == ZoneClearSoldierPhase::HoldFormation) saw_hold = true;
            if (s.phase == ZoneClearSoldierPhase::VictoryPatrol && s.anim == ZoneClearSoldierAnim::Walk) {
                if (saw_pause) {
                    saw_resume_patrol = true;
                } else {
                    saw_patrol = true;
                }
            }
            if (s.phase == ZoneClearSoldierPhase::PatrolPause && s.anim == ZoneClearSoldierAnim::Idle) {
                saw_pause = true;
            }
        }
    }

    REQUIRE(saw_regroup);
    REQUIRE(saw_reload);
    REQUIRE(saw_hold);
    REQUIRE(saw_patrol);
    REQUIRE(saw_pause);
    REQUIRE(saw_resume_patrol);
    REQUIRE(reload_clicks == 1);
}

TEST_CASE("ZoneClearCinematic starts leftward near right edge and reverses patrol cleanly at map edges",
          "[client][cinematic][zone_clear]") {
    const MapDef map = make_zone_clear_map(false);

    // Starting close to the right edge chooses leftward patrol
    const std::vector<ZoneClearSoldierInput> soldiers{
        make_soldier(1, {map.width - 300.0f, 920.0f, 0.0f}, false, true),
    };

    ZoneClearCinematic cinematic;
    cinematic.begin(map, 123u, soldiers);
    REQUIRE(cinematic.patrol_dir() == Catch::Approx(-1.0f));

    // Place a patrol run that reaches the right edge quickly on a short map
    MapDef short_map = make_zone_clear_map(false);
    short_map.width = 700.0f;
    ZoneClearCinematic edge_cinematic;
    edge_cinematic.begin(short_map, 5u, {make_soldier(1, {420.0f, 920.0f, 0.0f}, false, true)});
    REQUIRE(edge_cinematic.patrol_dir() == Catch::Approx(-1.0f));

    bool flipped_direction = false;
    for (int i = 0; i < 300; ++i) {
        edge_cinematic.update(0.05f);
        const ZoneClearSoldierState* s = edge_cinematic.find_soldier(1);
        REQUIRE(s != nullptr);
        REQUIRE(s->pos.x >= 48.0f);
        REQUIRE(s->pos.x <= short_map.width - 48.0f);
        REQUIRE(s->pos.y >= short_map.road_y_min + 8.0f);
        REQUIRE(s->pos.y <= short_map.road_y_max - 12.0f);
        if (edge_cinematic.patrol_dir() > 0.0f) {
            flipped_direction = true;
        }
    }
    REQUIRE(flipped_direction);
}

TEST_CASE("ZoneClearCinematic camera_target tracks squad centroid with look-ahead and reset clears state",
          "[client][cinematic][zone_clear]") {
    const MapDef map = make_zone_clear_map(false);
    const std::vector<ZoneClearSoldierInput> soldiers{
        make_soldier(1, {1000.0f, 920.0f, 0.0f}, false, true),
        make_soldier(2, {1200.0f, 940.0f, 0.0f}, false, false),
    };

    ZoneClearCinematic cinematic;
    cinematic.begin(map, 555u, soldiers);

    const Vec3 t0 = cinematic.camera_target();
    REQUIRE(t0.x == Catch::Approx(1100.0f));
    REQUIRE(t0.y >= map.road_y_min);
    REQUIRE(t0.y <= map.road_y_max);

    for (int i = 0; i < 100; ++i) {
        cinematic.update(0.05f);
    }
    float sum_x = 0.0f;
    for (const auto& s : cinematic.soldiers()) sum_x += s.pos.x;
    const float avg_x = sum_x / static_cast<float>(cinematic.soldiers().size());
    REQUIRE(cinematic.camera_target().x == Catch::Approx(avg_x + cinematic.patrol_dir() * 90.0f).margin(1.0f));

    cinematic.reset();
    REQUIRE_FALSE(cinematic.active());
    REQUIRE(cinematic.elapsed_sec() == Catch::Approx(0.0f));
    REQUIRE(cinematic.soldiers().empty());
    REQUIRE(cinematic.drain_events().empty());
}
