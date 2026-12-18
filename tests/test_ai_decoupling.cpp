#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "MatchRoom.hpp"
#include "SimTypes.hpp"
#include "ai/EnemyAI.hpp"
#include "ai/Navigation.hpp"
#include "ai/SoldierAI.hpp"
#include "content/ContentRegistry.hpp"

#include <cmath>
#include <memory>
#include <vector>

using namespace undying;
using namespace undying::net;
using namespace undying::server;
using namespace undying::server::ai;

namespace {

MapDef make_test_map(bool circular = false) {
    MapDef map;
    map.id = "test_map";
    map.width = 2000.0f;
    map.road_y_min = 400.0f;
    map.road_y_max = 580.0f;
    map.circular_wrap = circular;
    return map;
}

class MockSoldierController final : public ISoldierController {
public:
    int calls = 0;
    SoldierIntent next_intent{};

    SoldierIntent decide(const SimWorldView& /*world*/, const SimActor& /*bot*/, ActorAIState& /*ai_state*/,
                         float /*dt*/, float /*depth_ratio*/) override {
        ++calls;
        return next_intent;
    }
};

class MockEnemyController final : public IEnemyController {
public:
    int calls = 0;
    EnemyIntent next_intent{};

    EnemyIntent decide(const SimWorldView& /*world*/, const SimActor& /*enemy*/, const EnemyDef& /*edef*/,
                       ActorAIState& /*ai_state*/, float /*dt*/, float /*depth_ratio*/) override {
        ++calls;
        return next_intent;
    }
};

} // namespace

TEST_CASE("AI Navigation helpers handle wrapping, obstacle avoidance, steering, and grenade ballistics",
          "[server][ai][navigation]") {
    SECTION("delta_x handles both linear and circular-wrap maps") {
        const MapDef linear = make_test_map(false);
        REQUIRE(delta_x(linear, 100.0f, 1900.0f) == Catch::Approx(1800.0f));

        const MapDef wrapped = make_test_map(true);
        REQUIRE(delta_x(wrapped, 100.0f, 1900.0f) == Catch::Approx(-200.0f));
        REQUIRE(delta_x(wrapped, 1900.0f, 100.0f) == Catch::Approx(200.0f));
    }

    SECTION("collides_any_obstacle and find_clear_spawn avoid static obstacles") {
        MapDef map = make_test_map(false);
        map.obstacles.push_back({"barricade", 500.0f, 490.0f, 45.0f, 20.0f, true});

        const FootprintBox blocked{Vec3{500.0f, 490.0f, 0.0f}, 20.0f, 12.0f, 96.0f};
        REQUIRE(collides_any_obstacle(map, blocked));

        const Vec3 clear = find_clear_spawn(map, Vec3{500.0f, 490.0f, 0.0f}, 20.0f, 12.0f, 96.0f);
        REQUIRE_FALSE(collides_any_obstacle(map, FootprintBox{clear, 20.0f, 12.0f, 96.0f}));
    }

    SECTION("compute_steering routes vertically around an obstacle ahead") {
        MapDef map = make_test_map(false);
        map.obstacles.push_back({"car", 350.0f, 490.0f, 40.0f, 20.0f, true});

        SimActor actor;
        actor.pos = Vec3{290.0f, 490.0f, 0.0f};
        actor.half_w = 20.0f;
        actor.half_d = 12.0f;
        actor.height = 96.0f;
        ActorAIState nav;

        float mx = 0.0f;
        float my = 0.0f;
        compute_steering(map, actor, nav, 200.0f, 0.0f, 180.0f, 1.0f / 60.0f, 0.65f, mx, my);
        REQUIRE(nav.nav_detour_timer > 0.0f);
        REQUIRE(std::abs(my) > 0.5f);
    }

    SECTION("solve_grenade_charge_for_distance round-trips accurately within throw envelope") {
        const float min_d = estimate_grenade_distance(0.0f);
        const float max_d = estimate_grenade_distance(1.0f);
        const float target = 0.5f * (min_d + max_d);
        const float charge = solve_grenade_charge_for_distance(target);
        REQUIRE(estimate_grenade_distance(charge) == Catch::Approx(target).margin(8.0f));
    }
}

TEST_CASE("HeuristicEnemyAI decides patrol, alert, chase, and melee intents directly from SimWorldView",
          "[server][ai][enemy]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const EnemyDef* zombie_def = registry.find_enemy("zombie");
    REQUIRE(zombie_def != nullptr);

    const MapDef map = make_test_map(false);
    std::vector<SimActor> actors(2);

    SimActor& soldier = actors[0];
    soldier.entity_id = 1;
    soldier.kind = NetEntityKind::Soldier;
    soldier.alive = true;
    soldier.pos = Vec3{200.0f, 490.0f, 0.0f};
    soldier.half_w = 20.0f;
    soldier.half_d = 12.0f;

    SimActor& enemy = actors[1];
    enemy.entity_id = 2;
    enemy.kind = NetEntityKind::Enemy;
    enemy.def_id = zombie_def->id;
    enemy.alive = true;
    enemy.half_w = zombie_def->footprint_half_w;
    enemy.half_d = zombie_def->footprint_half_d;
    enemy.height = zombie_def->height;
    enemy.pos = Vec3{1200.0f, 490.0f, 0.0f};
    enemy.ai.patrol_origin_x = 1200.0f;

    const std::vector<SimHazardZone> hazards;
    const std::vector<SimPickup> pickups;
    const SimWorldView world{map, registry, actors, hazards, pickups, 1};

    HeuristicEnemyAI ai;
    constexpr float dt = 1.0f / 60.0f;

    // Far outside sight radius -> patrol
    const EnemyIntent patrol = ai.decide(world, enemy, *zombie_def, enemy.ai, dt, 0.65f);
    REQUIRE(patrol.action == EnemyActionKind::Patrol);
    REQUIRE_FALSE(patrol.become_alerted);

    // Within sight radius but outside melee reach -> alert and move toward soldier
    enemy.pos.x = 200.0f + zombie_def->sight_radius * 0.5f;
    const EnemyIntent chase = ai.decide(world, enemy, *zombie_def, enemy.ai, dt, 0.65f);
    REQUIRE(chase.become_alerted);
    REQUIRE(chase.action == EnemyActionKind::Move);
    REQUIRE(chase.move_x < 0.0f);
    REQUIRE_FALSE(chase.facing_right);

    // Within melee reach -> melee attack
    enemy.alerted = true;
    enemy.pos.x = 225.0f;
    const EnemyIntent melee = ai.decide(world, enemy, *zombie_def, enemy.ai, dt, 0.65f);
    REQUIRE(melee.action == EnemyActionKind::MeleeAttack);
    REQUIRE(melee.target_entity_id == soldier.entity_id);
}

TEST_CASE("HeuristicSoldierAI decides engagement and self-heal intents directly from SimWorldView",
          "[server][ai][soldier]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const SoldierDef* sdef = registry.find_soldier("idf");
    REQUIRE(sdef != nullptr);

    const MapDef map = make_test_map(false);
    std::vector<SimActor> actors(3);

    // Human leader
    SimActor& leader = actors[0];
    leader.entity_id = 1;
    leader.owner_player_id = 10;
    leader.kind = NetEntityKind::Soldier;
    leader.def_id = sdef->id;
    leader.alive = true;
    leader.facing_right = true;
    leader.pos = Vec3{300.0f, 490.0f, 0.0f};

    // AI Bot teammate (injured with medkit, aligned enemy ahead)
    SimActor& bot = actors[1];
    bot.entity_id = 2;
    bot.owner_player_id = net::kBotPlayerIdBase;
    bot.is_bot = true;
    bot.kind = NetEntityKind::Soldier;
    bot.def_id = sdef->id;
    bot.alive = true;
    bot.pos = Vec3{220.0f, 490.0f, 0.0f};
    bot.max_health = 100.0f;
    bot.health = 25.0f;
    bot.consumable = NetConsumableKind::Medkit;
    bot.stats.set_base(StatId::WalkSpeed, sdef->walk_speed);
    bot.stats.set_base(StatId::SprintSpeed, sdef->sprint_speed);

    // Enemy in front of bot and depth-aligned
    SimActor& enemy = actors[2];
    enemy.entity_id = 3;
    enemy.kind = NetEntityKind::Enemy;
    enemy.def_id = "zombie";
    enemy.alive = true;
    enemy.pos = Vec3{420.0f, 490.0f, 0.0f};

    const std::vector<SimHazardZone> hazards;
    const std::vector<SimPickup> pickups;
    const SimWorldView world{map, registry, actors, hazards, pickups, 10};

    HeuristicSoldierAI ai;
    const SoldierIntent intent = ai.decide(world, bot, bot.ai, 1.0f / 60.0f, 0.65f);
    REQUIRE(intent.heal_self);
    REQUIRE(intent.shoot);
    REQUIRE(intent.has_facing);
    REQUIRE(intent.facing_right);
}

TEST_CASE("MatchRoom executes injected custom ISoldierController and IEnemyController policies",
          "[server][ai][injection]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    MatchRoom room(8001, GameMode::ClearTheZone, *map, 42, registry);
    std::string err;
    REQUIRE(room.add_player(1, "Host", "idf", err));
    REQUIRE(room.add_bot(1, "idf", err));
    REQUIRE(room.update_player(1, {"idf", true, true}, err));
    REQUIRE(room.started());

    room.clear_enemies_for_test();
    const std::uint32_t enemy_id = room.spawn_enemy_at("zombie", Vec3{700.0f, 490.0f, 0.0f}, false, true);
    REQUIRE(enemy_id != 0);

    auto soldier_ctrl = std::make_unique<MockSoldierController>();
    soldier_ctrl->next_intent.move_x = 1.0f;
    soldier_ctrl->next_intent.has_facing = true;
    soldier_ctrl->next_intent.facing_right = true;
    auto* soldier_ptr = soldier_ctrl.get();

    auto enemy_ctrl = std::make_unique<MockEnemyController>();
    enemy_ctrl->next_intent.action = EnemyActionKind::Move;
    enemy_ctrl->next_intent.move_x = -1.0f;
    enemy_ctrl->next_intent.use_run_speed = true;
    enemy_ctrl->next_intent.has_facing = true;
    enemy_ctrl->next_intent.facing_right = false;
    auto* enemy_ptr = enemy_ctrl.get();

    room.set_soldier_controller(std::move(soldier_ctrl));
    room.set_enemy_controller(std::move(enemy_ctrl));

    const auto before = room.build_snapshot_for(1);
    float bot_x_before = 0.0f;
    float enemy_x_before = 0.0f;
    for (const auto& e : before.entities) {
        if (is_bot_player_id(e.owner_player_id)) bot_x_before = e.pos.x;
        if (e.entity_id == enemy_id) enemy_x_before = e.pos.x;
    }

    for (int i = 0; i < 10; ++i) {
        room.tick(1.0f / 60.0f);
    }

    REQUIRE(soldier_ptr->calls == 10);
    REQUIRE(enemy_ptr->calls == 10);

    const auto after = room.build_snapshot_for(1);
    float bot_x_after = 0.0f;
    float enemy_x_after = 0.0f;
    for (const auto& e : after.entities) {
        if (is_bot_player_id(e.owner_player_id)) bot_x_after = e.pos.x;
        if (e.entity_id == enemy_id) enemy_x_after = e.pos.x;
    }

    REQUIRE(bot_x_after > bot_x_before);
    REQUIRE(enemy_x_after < enemy_x_before);

    // Passing nullptr safely restores default heuristic controllers
    room.set_soldier_controller(nullptr);
    room.set_enemy_controller(nullptr);
    room.tick(1.0f / 60.0f);
}
