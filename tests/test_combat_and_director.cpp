#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "AIDirector.hpp"
#include "MatchRoom.hpp"
#include "MatchSpawner.hpp"
#include "content/ContentRegistry.hpp"

#include <limits>

using namespace undying;
using namespace undying::net;
using namespace undying::server;

namespace {

const NetEntityState* find_player(const WorldSnapshotMsg& snap, std::uint32_t player_id) {
    for (const auto& e : snap.entities) {
        if (e.owner_player_id == player_id) return &e;
    }
    return nullptr;
}

const NetEntityState* find_entity(const WorldSnapshotMsg& snap, std::uint32_t entity_id) {
    for (const auto& e : snap.entities) {
        if (e.entity_id == entity_id) return &e;
    }
    return nullptr;
}

} // namespace

TEST_CASE("AIDirector transitions cleanly through BuildUp -> Peak -> Relax and handles Witch horde", "[server][director]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    AIDirector director(GameMode::Survival, 42, registry);
    REQUIRE(director.phase() == DirectorPhase::BuildUp);
    REQUIRE(director.wave_number() == 1);

    DirectorTelemetry tel{};
    tel.player_count = 2;
    tel.avg_hp_ratio = 1.0f;

    // Advance past BuildUp (14s) -> Peak
    int peak_spawns = 0;
    for (int i = 0; i < 16; ++i) {
        tel.elapsed_sec += 1.0f;
        const auto reqs = director.update(1.0f, tel);
        if (director.phase() == DirectorPhase::Peak) {
            peak_spawns += static_cast<int>(reqs.size());
        }
    }
    REQUIRE(director.phase() == DirectorPhase::Peak);
    REQUIRE(peak_spawns > 0);

    // High squad stress transitions Peak -> Relax early
    tel.downed_or_pinned = 1;
    for (int i = 0; i < 8; ++i) {
        tel.elapsed_sec += 1.0f;
        director.update(1.0f, tel);
    }
    REQUIRE(director.phase() == DirectorPhase::Relax);

    // Relax completes -> back to BuildUp on Wave 2
    tel.downed_or_pinned = 0;
    for (int i = 0; i < 10; ++i) {
        tel.elapsed_sec += 1.0f;
        director.update(1.0f, tel);
    }
    REQUIRE(director.phase() == DirectorPhase::BuildUp);
    REQUIRE(director.wave_number() >= 2);

    // Witch scream forces immediate Peak horde
    const auto witch_reqs = director.trigger_witch_horde(6, tel);
    REQUIRE(director.phase() == DirectorPhase::Peak);
    REQUIRE(witch_reqs.size() >= 6);
}

TEST_CASE("AIDirector unlocks Specials progressively and spawns start on the left pushing right", "[server][director]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    SECTION("Survival repeats the arena, centers squad spawn, keeps enemies ahead, and starts with commons") {
        MatchRoom room(2010, GameMode::Survival, *map, 55, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Lead", "idf", err));
        REQUIRE(room.start_match(err));

        const int repeats = registry.gameplay_config().survival_map_repeats;
        REQUIRE(repeats >= 1);
        REQUIRE(room.map().width == Catch::Approx(map->width * static_cast<float>(repeats)));

        const auto snap = room.build_snapshot_for(1);
        const auto* p1 = find_player(snap, 1);
        REQUIRE(p1 != nullptr);
        REQUIRE(p1->pos.x > 2000.0f);
        REQUIRE(room.map().width - p1->pos.x > 2000.0f);
        REQUIRE(p1->pos.x == Catch::Approx(room.map().width * 0.5f).margin(150.0f));

        int enemy_count = 0;
        for (const auto& e : snap.entities) {
            if (e.kind == NetEntityKind::Enemy) {
                ++enemy_count;
                REQUIRE(e.pos.x > p1->pos.x + 500.0f); // Strictly ahead to the right
                const auto* edef = registry.find_enemy_by_id(e.content_id);
                REQUIRE(edef != nullptr);
                REQUIRE_FALSE(edef->is_special()); // Survival starts strictly with common zombies
            }
        }
        REQUIRE(enemy_count > 0);
    }

    SECTION("ClearTheZone keeps base map width and spawns near left edge") {
        MatchRoom room(2011, GameMode::ClearTheZone, *map, 55, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Lead", "idf", err));
        REQUIRE(room.start_match(err));

        REQUIRE(room.map().width == Catch::Approx(map->width));
        const auto snap = room.build_snapshot_for(1);
        const auto* p1 = find_player(snap, 1);
        REQUIRE(p1 != nullptr);
        REQUIRE(p1->pos.x < 450.0f);
    }

    SECTION("Director horde spawns flip side instead of trapping players near either border") {
        auto check_border_spawns = [&](std::uint32_t match_id, float player_x) {
            MatchRoom room(match_id, GameMode::Survival, *map, 77, registry);
            std::string err;
            REQUIRE(room.add_player(1, "Lead", "idf", err));
            REQUIRE(room.start_match(err));
            room.clear_enemies_for_test();
            room.set_player_position_for_test(1, {player_x, 910.0f, 0.0f}, true);
            REQUIRE(room.apply_cheat(1, {CheatAction::TriggerExtraction, "", 0}, err));

            const auto snap = room.build_snapshot_for(1);
            int enemy_count = 0;
            for (const auto& e : snap.entities) {
                if (e.kind == NetEntityKind::Enemy && e.alive) {
                    ++enemy_count;
                    REQUIRE(std::abs(e.pos.x - player_x) >= 550.0f);
                }
            }
            REQUIRE(enemy_count > 0);
        };

        const float expanded_w = map->width * static_cast<float>(registry.gameplay_config().survival_map_repeats);
        check_border_spawns(2012, 120.0f);
        check_border_spawns(2013, expanded_w - 120.0f);
    }

    SECTION("AIDirector spawns only common zombies early, then unlocks specials over time") {
        AIDirector director(GameMode::Survival, 99, registry);
        DirectorTelemetry tel{};
        tel.player_count = 2;
        tel.squad_x = 300.0f;

        // First 18 seconds: ONLY common zombies, and strictly from the right edge!
        for (int s = 0; s < 18; ++s) {
            tel.elapsed_sec = static_cast<float>(s);
            for (const auto& req : director.update(1.0f, tel)) {
                const auto* edef = registry.find_enemy(req.enemy_id);
                REQUIRE(edef != nullptr);
                REQUIRE_FALSE(edef->is_special());
                REQUIRE(req.from_right_edge);
            }
        }

        // Later (t = 25s..90s): specials unlock and start appearing
        bool saw_special = false;
        for (int s = 18; s < 95; ++s) {
            tel.elapsed_sec = static_cast<float>(s);
            for (const auto& req : director.update(1.0f, tel)) {
                const auto* edef = registry.find_enemy(req.enemy_id);
                if (edef && edef->is_special()) {
                    saw_special = true;
                }
            }
        }
        REQUIRE(saw_special);
    }
}

TEST_CASE("Difficulty drives director caps and special unlock timing", "[server][director][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    const AIDirector normal(GameMode::Survival, 7, registry, Difficulty::Normal, ThreatDef{});
    REQUIRE(normal.max_commons_for(1) == 14); // (6 + 3 + 2 survival wave term) * 1.25
    REQUIRE(normal.max_commons_for(4) == 25); // (6 + 12 + 2) * 1.25
    REQUIRE(normal.max_specials_for(4) == 5);

    ThreatDef sunset;
    sunset.spawn_mult = 1.40f;
    sunset.special_cap_mult = 1.15f;
    const AIDirector nightmare(GameMode::Survival, 7, registry, Difficulty::Nightmare, sunset);
    REQUIRE(nightmare.max_commons_for(4) == 55); // (6 + 12 + 2 wave) * 1.95 * 1.40
    REQUIRE(nightmare.max_specials_for(4) == 8);  // 10.06 clamped to 8

    SECTION("Nightmare spawns a special during the first build-up; Easy does not") {
        auto run = [&](Difficulty difficulty, int seconds) {
            AIDirector director(GameMode::Survival, 7, registry, difficulty, ThreatDef{});
            DirectorTelemetry tel{};
            tel.player_count = 2;
            bool saw_special = false;
            for (int s = 0; s < seconds; ++s) {
                tel.elapsed_sec = static_cast<float>(s);
                for (const auto& req : director.update(1.0f, tel)) {
                    const auto* edef = registry.find_enemy(req.enemy_id);
                    if (edef && edef->is_special()) {
                        saw_special = true;
                    }
                }
            }
            return saw_special;
        };
        REQUIRE(run(Difficulty::Nightmare, 13));
        REQUIRE_FALSE(run(Difficulty::Easy, 40));
    }
}

TEST_CASE("Difficulty and player count scale zombie health and rosters", "[server][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    auto spawn_hp = [&](Difficulty difficulty, int players) {
        MatchRoom room(static_cast<std::uint32_t>(5300 + players), GameMode::ClearTheZone, *map, 9, registry, difficulty);
        std::string err;
        for (int i = 0; i < players; ++i) {
            REQUIRE(room.add_player(static_cast<std::uint32_t>(i + 1), "P", "idf", err));
        }
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {2500.0f, 950.0f, 0.0f}, false, false);
        const auto snap = room.build_snapshot_for(1);
        for (const auto& e : snap.entities) {
            if (e.kind == NetEntityKind::Enemy) return e.max_health;
        }
        return 0.0f;
    };

    REQUIRE(spawn_hp(Difficulty::Normal, 1) == Catch::Approx(55.0f));
    REQUIRE(spawn_hp(Difficulty::Normal, 4) == Catch::Approx(55.0f * 1.45f));
    REQUIRE(spawn_hp(Difficulty::Nightmare, 1) == Catch::Approx(55.0f * 1.55f));

    MatchRoom room(5400, GameMode::ClearTheZone, *map, 10, registry, Difficulty::Nightmare);
    std::string err;
    REQUIRE(room.add_player(1, "P", "idf", err));
    REQUIRE(room.start_match(err));
    REQUIRE(room.difficulty() == Difficulty::Nightmare);
}

TEST_CASE("Downed Last Stand, teammate hold-to-revive, and 3-down permanent death", "[server][combat]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    MatchRoom room(2001, GameMode::ClearTheZone, *map, 11, registry);
    std::string err;
    REQUIRE(room.add_player(1, "Alice", "idf", err));
    REQUIRE(room.add_player(2, "Bob", "p90", err));
    REQUIRE(room.start_match(err));
    room.clear_enemies_for_test();
    room.spawn_enemy_at("zombie", {2500.0f, 950.0f, 0.0f}, false, false);

    room.set_player_position_for_test(1, {1200.0f, 950.0f, 0.0f}, true);
    room.set_player_position_for_test(2, {1240.0f, 950.0f, 0.0f}, false);

    // Down player 1 -> switches to Last Stand infinite sidearm with 30s bleedout
    room.damage_player_for_test(1, 120.0f);
    auto snap = room.build_snapshot_for(1);
    const auto* p1 = find_player(snap, 1);
    REQUIRE(p1 != nullptr);
    REQUIRE(p1->alive);
    REQUIRE(p1->downed);
    REQUIRE(p1->downs_count == 1);
    REQUIRE(p1->using_sidearm);
    REQUIRE(p1->reserve_ammo < 0);
    REQUIRE(p1->bleedout_timer == Catch::Approx(30.0f));

    // Teammate 2 holds E (kInteract) for 3.1s -> revives player 1 at 50% HP
    room.submit_input(2, {1, 0.0f, 0.0f, InputFlags::kInteract, 0.0f});
    for (int i = 0; i < 190; ++i) {
        room.tick(1.0f / 60.0f);
    }
    snap = room.build_snapshot_for(1);
    p1 = find_player(snap, 1);
    REQUIRE(p1 != nullptr);
    REQUIRE(p1->alive);
    REQUIRE_FALSE(p1->downed);
    REQUIRE(p1->health == Catch::Approx(50.0f));

    // 2nd down -> downed again; 3rd down -> instant permanent death!
    room.damage_player_for_test(1, 100.0f);
    snap = room.build_snapshot_for(1);
    REQUIRE(find_player(snap, 1)->downed);
    REQUIRE(find_player(snap, 1)->downs_count == 2);

    // Revive once more, then down a 3rd time
    for (int i = 0; i < 190; ++i) {
        room.tick(1.0f / 60.0f);
    }
    REQUIRE_FALSE(find_player(room.build_snapshot_for(1), 1)->downed);

    room.damage_player_for_test(1, 100.0f);
    snap = room.build_snapshot_for(1);
    p1 = find_player(snap, 1);
    REQUIRE_FALSE(p1->alive);
    REQUIRE(p1->downs_count == 3);
}

TEST_CASE("Special infected counterplay: Spear frontal guard, Smoke stun, Acid puddles, Witch scream", "[server][combat]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    SECTION("Spear blocks frontal IDF shots while Scout pierces frontal guard") {
        MatchRoom room(2002, GameMode::ClearTheZone, *map, 22, registry);
        std::string err;
        REQUIRE(room.add_player(1, "IDF", "idf", err));
        REQUIRE(room.add_player(2, "Scout", "scout", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 950.0f, 0.0f}, true);
        room.set_player_position_for_test(2, {960.0f, 950.0f, 0.0f}, true);
        const auto spear_id = room.spawn_enemy_at("spear", {1220.0f, 950.0f, 0.0f}, false, true);

        // Let Spear enter mid-range Protect guard stance facing the players
        room.tick(0.05f);
        const float hp_before = find_entity(room.build_snapshot_for(1), spear_id)->health;

        // IDF shoots frontal guard -> mitigated to 20% damage (44 * 0.20 = 8.8)
        room.submit_input(1, {1, 0.0f, 0.0f, InputFlags::kShoot, 0.0f});
        room.tick(1.0f / 60.0f);
        const float hp_after_idf = find_entity(room.build_snapshot_for(1), spear_id)->health;
        const float idf_dealt = hp_before - hp_after_idf;
        REQUIRE(idf_dealt > 0.0f);
        REQUIRE(idf_dealt < 12.0f);

        // Scout shoots frontal guard -> pierces guard for full 50 damage (scout_rifle balance)!
        room.submit_input(2, {1, 0.0f, 0.0f, InputFlags::kShoot, 0.0f});
        room.tick(1.0f / 60.0f);
        const float hp_after_scout = find_entity(room.build_snapshot_for(2), spear_id)->health;
        const float scout_dealt = hp_after_idf - hp_after_scout;
        REQUIRE(scout_dealt > 45.0f);
    }

    SECTION("Smoke clouds stun infected and acid puddles damage soldiers") {
        MatchRoom room(2003, GameMode::ClearTheZone, *map, 33, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Runner", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 950.0f, 0.0f}, true);
        const auto z_id = room.spawn_enemy_at("zombie", {1400.0f, 950.0f, 0.0f}, false, true);

        room.spawn_hazard_zone(NetHazardKind::SmokeCloud, 1400.0f, 950.0f, 150.0f, 60.0f, 5.0f, 0.0f);
        room.spawn_hazard_zone(NetHazardKind::AcidPuddle, 1000.0f, 950.0f, 80.0f, 40.0f, 5.0f, 20.0f);

        for (int i = 0; i < 30; ++i) {
            room.tick(1.0f / 60.0f);
        }

        const auto snap = room.build_snapshot_for(1);
        const auto* z = find_entity(snap, z_id);
        const auto* p1 = find_player(snap, 1);
        REQUIRE(z != nullptr);
        REQUIRE(z->smoke_stunned);
        REQUIRE(p1 != nullptr);
        REQUIRE(p1->health < 95.0f);
    }

    SECTION("Startled Witch screams and summons horde reinforcements") {
        MatchRoom room(2004, GameMode::ClearTheZone, *map, 44, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Scout", "scout", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 950.0f, 0.0f}, true);
        room.spawn_enemy_at("witch", {1120.0f, 950.0f, 0.0f}, false, false);

        const std::size_t before_count = room.build_snapshot_for(1).entities.size();
        room.tick(0.05f);
        room.tick(0.05f);

        const auto events = room.drain_combat_events();
        bool screamed = false;
        for (const auto& ev : events) {
            if (ev.kind == CombatEventKind::WitchScream) screamed = true;
        }
        REQUIRE(screamed);
        REQUIRE(room.build_snapshot_for(1).entities.size() > before_count);
    }

    SECTION("Headshot alignment deals 2x double damage and repeated kicks keep kicking") {
        MatchRoom room(2005, GameMode::ClearTheZone, *map, 55, registry);
        std::string err;
        REQUIRE(room.add_player(1, "IDF", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        // Enemy stands +38px lower on road so IDF's horizontal shot slices across enemy's head
        room.set_player_position_for_test(1, {1000.0f, 940.0f, 0.0f}, true);
        const auto witch_id = room.spawn_enemy_at("witch", {1200.0f, 978.0f, 0.0f}, false, false);
        const float hp_before = find_entity(room.build_snapshot_for(1), witch_id)->health;

        room.submit_input(1, {1, 0.0f, 0.0f, InputFlags::kShoot, 0.0f});
        room.tick(1.0f / 60.0f);
        const float hp_after = find_entity(room.build_snapshot_for(1), witch_id)->health;
        // IDF base damage 44 * 2.0 headshot = 88!
        REQUIRE((hp_before - hp_after) == Catch::Approx(88.0f));

        // Holding/repeating kShove over 1.0s fires multiple consecutive kicks (cooldown 0.35s)
        room.drain_combat_events();
        room.submit_input(1, {2, 0.0f, 0.0f, InputFlags::kShove, 0.0f});
        int shove_events = 0;
        for (int i = 0; i < 65; ++i) {
            room.tick(1.0f / 60.0f);
            for (const auto& ev : room.drain_combat_events()) {
                if (ev.kind == CombatEventKind::Shove) ++shove_events;
            }
        }
        REQUIRE(shove_events >= 2);
    }

    SECTION("Corner-wedged zombie still lands melee attacks instead of running in place") {
        MatchRoom room(2006, GameMode::ClearTheZone, *map, 66, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Tank", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 1020.0f, 0.0f}, true);
        const auto zid = room.spawn_enemy_at("zombie", {1046.0f, 995.0f, 0.0f}, false, true);

        const float hp_before = find_player(room.build_snapshot_for(1), 1)->health;
        for (int i = 0; i < 30; ++i) {
            room.tick(1.0f / 60.0f);
        }
        const float hp_after = find_player(room.build_snapshot_for(1), 1)->health;
        REQUIRE(hp_after < hp_before);

        // Kicking deals melee damage, shoves far back, and keeps zombie grounded (no flying!)
        const float z_hp0 = find_entity(room.build_snapshot_for(1), zid)->health;
        const float z_x0 = find_entity(room.build_snapshot_for(1), zid)->pos.x;
        room.submit_input(1, {1, 0.0f, 0.0f, InputFlags::kShove, 0.0f});
        for (int i = 0; i < 30; ++i) {
            room.tick(1.0f / 60.0f);
            REQUIRE(find_entity(room.build_snapshot_for(1), zid)->pos.z == Catch::Approx(0.0f));
        }
        const auto snap_after = room.build_snapshot_for(1);
        const auto* z_after = find_entity(snap_after, zid);
        REQUIRE(z_after->health < z_hp0);
        REQUIRE(z_after->pos.x > z_x0 + 70.0f);
    }

    SECTION("Bullet tracer target_x matches exact weapon max_range for Scout, P90, and IDF") {
        struct Case {
            const char* soldier_id;
            const char* weapon_id;
        };
        const Case cases[] = {
            {"scout", "scout_rifle"},
            {"p90", "p90_smg"},
            {"idf", "idf_rifle"},
        };
        for (const auto& c : cases) {
            const WeaponDef* wdef = registry.find_weapon(c.weapon_id);
            REQUIRE(wdef != nullptr);

            MatchRoom room(2007, GameMode::ClearTheZone, *map, 77, registry);
            std::string err;
            REQUIRE(room.add_player(1, "Tester", c.soldier_id, err));
            REQUIRE(room.start_match(err));
            room.clear_enemies_for_test();

            room.set_player_position_for_test(1, {500.0f, 960.0f, 0.0f}, true);
            room.drain_combat_events();
            room.submit_input(1, {1, 0.0f, 0.0f, InputFlags::kShoot, 0.0f});
            room.tick(1.0f / 60.0f);

            bool found_shot = false;
            for (const auto& ev : room.drain_combat_events()) {
                if (ev.kind == CombatEventKind::Shot) {
                    found_shot = true;
                    REQUIRE(ev.target_x == Catch::Approx(500.0f + wdef->max_range));
                }
            }
            REQUIRE(found_shot);
        }
    }
}

TEST_CASE("Server-validated Developer/QA cheats and guaranteed Witch encounters work cleanly", "[server][cheats]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);
    const EnemyDef* witch_def = registry.find_enemy("witch");
    REQUIRE(witch_def != nullptr);

    SECTION("Clear the Zone spawns a longer roster with at least one guaranteed Witch") {
        MatchRoom room(2101, GameMode::ClearTheZone, *map, 101, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Alpha", "idf", err));
        REQUIRE(room.start_match(err));

        const auto snap = room.build_snapshot_for(1);
        int enemies = 0;
        int witches = 0;
        for (const auto& e : snap.entities) {
            if (e.kind == NetEntityKind::Enemy) {
                ++enemies;
                if (e.content_id == witch_def->runtime_id) ++witches;
            }
        }
        REQUIRE(enemies >= 30);
        REQUIRE(witches >= 1);
    }

    SECTION("MatchRoom cheats toggle God Mode, Infinite Ammo, HP=1, Spawn Witch, and Kill All") {
        MatchRoom room(2102, GameMode::ClearTheZone, *map, 202, registry);
        std::string err;
        REQUIRE(room.add_player(1, "QA", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        REQUIRE_FALSE(room.cheats_used());

        // Set HP = 1
        REQUIRE(room.apply_cheat(1, {CheatAction::SetHealthOne, "", 0}, err));
        REQUIRE(room.cheats_used());
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health == Catch::Approx(1.0f));

        // Toggle God Mode -> incoming damage is completely ignored
        REQUIRE(room.apply_cheat(1, {CheatAction::ToggleGodMode, "", 0}, err));
        REQUIRE(room.god_mode_active());
        room.damage_player_for_test(1, 50.0f);
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health == Catch::Approx(1.0f));
        REQUIRE_FALSE(find_player(room.build_snapshot_for(1), 1)->downed);

        // Heal Full restores full health
        REQUIRE(room.apply_cheat(1, {CheatAction::HealFull, "", 0}, err));
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health ==
                Catch::Approx(find_player(room.build_snapshot_for(1), 1)->max_health));

        // Toggle Infinite Ammo -> shooting never depletes magazine
        REQUIRE(room.apply_cheat(1, {CheatAction::ToggleInfiniteAmmo, "", 0}, err));
        const auto mag_before = find_player(room.build_snapshot_for(1), 1)->mag_ammo;
        room.submit_input(1, {1, 0.0f, 0.0f, InputFlags::kShoot, 0.0f});
        room.tick(1.0f / 60.0f);
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->mag_ammo == mag_before);

        // Spawn Witch ahead -> appears in snapshot
        REQUIRE(room.apply_cheat(1, {CheatAction::SpawnEnemy, "witch", 0}, err));
        bool found_witch = false;
        for (const auto& e : room.build_snapshot_for(1).entities) {
            if (e.kind == NetEntityKind::Enemy && e.content_id == witch_def->runtime_id) {
                found_witch = true;
            }
        }
        REQUIRE(found_witch);

        // Reject unknown enemy id cleanly
        REQUIRE_FALSE(room.apply_cheat(1, {CheatAction::SpawnEnemy, "does_not_exist", 0}, err));

        // Kill All Infected triggers Clear the Zone victory once match is underway
        for (int i = 0; i < 6; ++i) {
            room.tick(1.0f / 60.0f);
        }
        REQUIRE(room.apply_cheat(1, {CheatAction::KillAllEnemies, "", 0}, err));
        REQUIRE(room.match_over());
        REQUIRE(room.victory());
    }

    SECTION("Dead enemy corpses are capped and cleaned up over time, and NaN inputs cannot leak projectiles") {
        MatchRoom room(2103, GameMode::Survival, *map, 303, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Survivor", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        // Spawn 45 enemies, kill them all, and advance one tick -> capped to <= 32 dead enemy corpses
        for (int i = 0; i < 45; ++i) {
            room.spawn_enemy_at("zombie", {1200.0f + static_cast<float>(i) * 15.0f, 960.0f, 0.0f}, false, false);
        }
        REQUIRE(room.apply_cheat(1, {CheatAction::KillAllEnemies, "", 0}, err));
        room.tick(0.1f);

        auto count_dead_enemies = [&]() {
            int n = 0;
            for (const auto& e : room.build_snapshot_for(1).entities) {
                if (e.kind == NetEntityKind::Enemy && !e.alive) ++n;
            }
            return n;
        };
        REQUIRE(count_dead_enemies() <= 32);

        // Advance past 12s corpse lifetime -> all dead enemy corpses cleaned up!
        for (int i = 0; i < 130; ++i) {
            room.tick(0.1f);
        }
        REQUIRE(count_dead_enemies() == 0);

        // NaN throw_charge input is sanitized and never leaves an immortal NaN projectile
        REQUIRE(room.apply_cheat(1, {CheatAction::ToggleGodMode, "", 0}, err));
        room.submit_input(1, {10, std::numeric_limits<float>::quiet_NaN(), 0.0f, InputFlags::kThrowRelease,
                              std::numeric_limits<float>::quiet_NaN()});
        for (int i = 0; i < 180; ++i) {
            room.tick(1.0f / 60.0f);
        }
        REQUIRE(room.build_snapshot_for(1).projectiles.empty());
    }
}

TEST_CASE("Normal 1p baseline roster parity and 4p Nightmare Sunset roster cap", "[server][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* street = registry.find_map("war_street_arena");
    const MapDef* sunset = registry.find_map("war_sunset_arena");
    REQUIRE(street != nullptr);
    REQUIRE(sunset != nullptr);

    auto count_enemies = [](const WorldSnapshotMsg& snap) {
        int count = 0;
        for (const auto& e : snap.entities) {
            if (e.kind == NetEntityKind::Enemy) ++count;
        }
        return count;
    };

    MatchRoom normal(5500, GameMode::ClearTheZone, *street, 11, registry);
    std::string err;
    REQUIRE(normal.add_player(1, "Solo", "idf", err));
    REQUIRE(normal.start_match(err));
    REQUIRE(count_enemies(normal.build_snapshot_for(1)) == 45);

    MatchRoom nightmare(5501, GameMode::ClearTheZone, *sunset, 12, registry, Difficulty::Nightmare);
    for (std::uint32_t i = 0; i < 4; ++i) {
        REQUIRE(nightmare.add_player(i + 1, "Squad", "idf", err));
    }
    REQUIRE(nightmare.start_match(err));
    {
        int high_tier_specials = 0;
        for (const auto& e : nightmare.build_snapshot_for(1).entities) {
            if (e.kind != NetEntityKind::Enemy) continue;
            const auto* edef = registry.find_enemy_by_id(e.content_id);
            if (edef && edef->is_special() && edef->director_cost >= 5) ++high_tier_specials;
        }
        // Nightmare unlocks every special tier at progress 0 (Witch plus high-tier specials).
        REQUIRE(high_tier_specials >= 2);
    }
    REQUIRE(count_enemies(nightmare.build_snapshot_for(1)) == 80);
    for (int i = 0; i < 60; ++i) {
        nightmare.tick(1.0f / 60.0f);
    }
    REQUIRE(nightmare.build_snapshot_for(1).entities.size() < 400);
}

TEST_CASE("Enemy spawns span the vertical road while staying above the bottom edge", "[server][spawn]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    auto check_enemy_y_band = [&](const WorldSnapshotMsg& snap) {
        float min_y = 1e9f;
        float max_y = -1e9f;
        int count = 0;
        for (const auto& e : snap.entities) {
            if (e.kind == NetEntityKind::Enemy && e.alive) {
                min_y = std::min(min_y, e.pos.y);
                max_y = std::max(max_y, e.pos.y);
                ++count;
            }
        }
        REQUIRE(count > 0);
        REQUIRE(min_y <= map->road_y_min + 36.0f);
        REQUIRE(max_y > 988.0f);
        REQUIRE(max_y <= map->road_y_max - 76.0f);
        REQUIRE((max_y - min_y) >= 200.0f);
    };

    SECTION("ClearTheZone initial roster spans vertically with bottom clearance") {
        MatchRoom room(5600, GameMode::ClearTheZone, *map, 11, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Solo", "idf", err));
        REQUIRE(room.start_match(err));
        check_enemy_y_band(room.build_snapshot_for(1));
    }

    SECTION("Survival director spawns span vertically with bottom clearance") {
        MatchRoom room(5601, GameMode::Survival, *map, 22, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Solo", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        REQUIRE(room.apply_cheat(1, {CheatAction::TriggerExtraction, "", 0}, err));
        check_enemy_y_band(room.build_snapshot_for(1));
    }
}

TEST_CASE("MatchSpawner builds deterministic initial spawn plans and respects road margins",
          "[server][spawner]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    const float y_low = enemy_spawn_y(*map, 0.0f);
    const float y_high = enemy_spawn_y(*map, 1.0f);
    REQUIRE(y_low >= map->road_y_min);
    REQUIRE(y_high == Catch::Approx(map->road_y_max - 80.0f));
    REQUIRE(y_high > 1000.0f);
    REQUIRE(y_high <= 1035.0f);
    REQUIRE(y_high > y_low);

    const auto& normal_preset = registry.difficulty_preset(static_cast<std::size_t>(Difficulty::Normal));
    const auto plan_a = build_initial_spawn_plan(GameMode::ClearTheZone, *map, 777, registry, normal_preset,
                                                 map->threat, 2, {}, 20.0f, 6.0f);
    const auto plan_b = build_initial_spawn_plan(GameMode::ClearTheZone, *map, 777, registry, normal_preset,
                                                 map->threat, 2, {}, 20.0f, 6.0f);

    REQUIRE(plan_a.enemies.size() == plan_b.enemies.size());
    REQUIRE_FALSE(plan_a.enemies.empty());
    REQUIRE(plan_a.pending_pickups.size() == plan_b.pending_pickups.size());
    REQUIRE_FALSE(plan_a.pending_pickups.empty());
    for (std::size_t i = 0; i < plan_a.enemies.size(); ++i) {
        REQUIRE(plan_a.enemies[i].enemy_id == plan_b.enemies[i].enemy_id);
        REQUIRE(plan_a.enemies[i].pos.x == Catch::Approx(plan_b.enemies[i].pos.x));
        REQUIRE(plan_a.enemies[i].pos.y == Catch::Approx(plan_b.enemies[i].pos.y));
    }
    REQUIRE(plan_a.pending_pickups.front().spawn_at_sec == Catch::Approx(20.0f));
}

TEST_CASE("Uncommon zombies spawn more frequently than Rare zombies across AIDirector and MatchSpawner",
          "[server][director][spawner]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    SECTION("AIDirector spawns both Uncommon and Rare once unlocked, with Uncommon >= 2x Rare") {
        AIDirector director(GameMode::Survival, 12345, registry, Difficulty::Normal, ThreatDef{});
        DirectorTelemetry tel{};
        tel.player_count = 4;
        tel.avg_hp_ratio = 1.0f;

        int normal_count = 0;
        int uncommon_count = 0;
        int rare_count = 0;
        int boss_count = 0;

        for (int s = 0; s < 1200; ++s) {
            tel.elapsed_sec = static_cast<float>(s);
            for (const auto& req : director.update(1.0f, tel)) {
                const EnemyDef* edef = registry.find_enemy(req.enemy_id);
                REQUIRE(edef != nullptr);
                switch (edef->category) {
                    case EnemyCategory::Normal: ++normal_count; break;
                    case EnemyCategory::Uncommon: ++uncommon_count; break;
                    case EnemyCategory::Rare: ++rare_count; break;
                    case EnemyCategory::Boss: ++boss_count; break;
                }
            }
        }

        REQUIRE(normal_count > uncommon_count);
        REQUIRE(uncommon_count > 0);
        REQUIRE(rare_count > 0);
        REQUIRE(boss_count == 0);
        REQUIRE(uncommon_count >= rare_count * 2);
    }

    SECTION("MatchSpawner plans Normal > Uncommon > Rare with Uncommon >= 2x Rare") {
        const MapDef* street = registry.find_map("war_street_arena");
        REQUIRE(street != nullptr);

        for (Difficulty diff : {Difficulty::Normal, Difficulty::Nightmare}) {
            const auto& preset = registry.difficulty_preset(static_cast<std::size_t>(diff));
            const auto plan = build_initial_spawn_plan(GameMode::ClearTheZone, *street, 777, registry, preset,
                                                       street->threat, 4, {}, 20.0f, 6.0f);
            int normal_count = 0;
            int uncommon_count = 0;
            int rare_count = 0;
            int boss_count = 0;
            for (const auto& spawn : plan.enemies) {
                const EnemyDef* edef = registry.find_enemy(spawn.enemy_id);
                REQUIRE(edef != nullptr);
                switch (edef->category) {
                    case EnemyCategory::Normal: ++normal_count; break;
                    case EnemyCategory::Uncommon: ++uncommon_count; break;
                    case EnemyCategory::Rare: ++rare_count; break;
                    case EnemyCategory::Boss: ++boss_count; break;
                }
            }

            REQUIRE(normal_count > uncommon_count);
            REQUIRE(uncommon_count > 0);
            REQUIRE(rare_count > 0);
            REQUIRE(boss_count == 0);
            REQUIRE(uncommon_count >= rare_count * 2);
        }
    }
}
