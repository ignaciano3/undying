#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "MatchRoom.hpp"
#include "content/ContentRegistry.hpp"

#include <algorithm>
#include <memory>
#include <vector>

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

TEST_CASE("Lobby bot management enforces host permissions, capacity, readiness, and human-only room lifecycle",
          "[server][bots][lobby]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    MatchRoom room(4001, GameMode::ClearTheZone, *map, 101, registry);
    std::string err;
    REQUIRE(room.add_player(10, "Host", "idf", err));
    REQUIRE(room.add_player(20, "Guest", "p90", err));

    // Non-host cannot add or remove bots
    REQUIRE_FALSE(room.add_bot(20, "scout", err));
    REQUIRE_FALSE(room.add_bot(999, "scout", err));

    // Unknown soldier class is rejected
    REQUIRE_FALSE(room.add_bot(10, "nonexistent_class", err));

    // Host adds 2 bots -> hits 4-player cap (2 humans + 2 bots)
    REQUIRE(room.add_bot(10, "scout", err));
    REQUIRE(room.add_bot(10, "scout", err));
    REQUIRE_FALSE(room.add_bot(10, "idf", err)); // Cap at 4 total

    const auto lobby = room.build_lobby_state();
    REQUIRE(lobby.players.size() == 4);

    std::vector<std::uint32_t> bot_ids;
    for (const auto& p : lobby.players) {
        if (p.is_bot) {
            REQUIRE(is_bot_player_id(p.player_id));
            REQUIRE(p.ready);
            bot_ids.push_back(p.player_id);
        } else {
            REQUIRE_FALSE(is_bot_player_id(p.player_id));
        }
    }
    REQUIRE(bot_ids.size() == 2);
    REQUIRE(lobby.players[2].name != lobby.players[3].name); // Disambiguated duplicate class names

    // player_ids() returns ONLY human player IDs
    const auto human_ids = room.player_ids();
    REQUIRE(human_ids.size() == 2);
    REQUIRE(std::find(human_ids.begin(), human_ids.end(), 10) != human_ids.end());
    REQUIRE(std::find(human_ids.begin(), human_ids.end(), 20) != human_ids.end());

    // Non-host cannot remove bot; host can remove one
    REQUIRE_FALSE(room.remove_bot(20, bot_ids[0], err));
    REQUIRE(room.remove_bot(10, bot_ids[0], err));
    REQUIRE(room.player_count() == 3);

    // Host leaves -> transfers host to remaining HUMAN (20), not the bot
    room.remove_player(10);
    REQUIRE_FALSE(room.empty());
    REQUIRE(room.host_player_id() == 20);
    REQUIRE(room.player_ids() == std::vector<std::uint32_t>{20});

    // Last human leaves -> room with only bots left becomes empty and clears bots
    room.remove_player(20);
    REQUIRE(room.empty());
    REQUIRE(room.player_ids().empty());
    REQUIRE(room.player_count() == 0);
}

TEST_CASE("AI friend soldiers spawn, follow leader, shoot threats, and defeat triggers if all humans die",
          "[server][bots][combat]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    MatchRoom room(4002, GameMode::ClearTheZone, *map, 202, registry);
    std::string err;
    REQUIRE(room.add_player(1, "Host", "idf", err));
    REQUIRE(room.add_bot(1, "idf", err));
    REQUIRE(room.add_bot(1, "scout", err));
    REQUIRE(room.update_player(1, {"idf", true, true}, err));
    REQUIRE(room.started());

    // Cannot add/remove bots once match has started
    REQUIRE_FALSE(room.add_bot(1, "p90", err));
    const auto lobby = room.build_lobby_state();
    std::uint32_t bot1_id = 0;
    std::uint32_t bot2_id = 0;
    for (const auto& p : lobby.players) {
        if (p.is_bot) {
            if (bot1_id == 0) {
                bot1_id = p.player_id;
            } else {
                bot2_id = p.player_id;
            }
        }
    }
    REQUIRE(bot1_id != 0);
    REQUIRE(bot2_id != 0);
    REQUIRE_FALSE(room.remove_bot(1, bot1_id, err));

    room.clear_enemies_for_test();
    // Keep a distant enemy so ClearTheZone doesn't end during combat checks
    room.spawn_enemy_at("zombie", {4500.0f, 950.0f, 0.0f}, false, false);

    // Move leader far ahead -> bots sprint to catch up
    const float bot1_start_x = find_player(room.build_snapshot_for(1), bot1_id)->pos.x;
    room.set_player_position_for_test(1, {2200.0f, 950.0f, 0.0f}, true);
    for (int i = 0; i < 120; ++i) {
        room.tick(1.0f / 60.0f);
    }
    const auto snap_after_follow = room.build_snapshot_for(1);
    const auto* b1 = find_player(snap_after_follow, bot1_id);
    const auto* b2 = find_player(snap_after_follow, bot2_id);
    REQUIRE(b1 != nullptr);
    REQUIRE(b2 != nullptr);
    REQUIRE(b1->pos.x > bot1_start_x + 300.0f);
    REQUIRE(b2->pos.x > bot1_start_x + 300.0f);

    // Bring leader & bots together, spawn an aligned zombie ~300px ahead of bot1 -> bot shoots it
    room.set_player_position_for_test(1, {1200.0f, 950.0f, 0.0f}, true);
    room.set_player_position_for_test(bot1_id, {1110.0f, 920.0f, 0.0f}, true);
    room.set_player_position_for_test(bot2_id, {1050.0f, 980.0f, 0.0f}, true);

    const std::uint32_t zid = room.spawn_enemy_at("zombie", {1410.0f, 920.0f, 0.0f}, false, false);
    const float z_hp_before = find_entity(room.build_snapshot_for(1), zid)->health;
    const std::uint32_t kills_before = room.kills();

    for (int i = 0; i < 90; ++i) {
        room.tick(1.0f / 60.0f);
    }

    const auto snap_combat = room.build_snapshot_for(1);
    const auto* z_after = find_entity(snap_combat, zid);
    const bool damaged_or_killed = (z_after == nullptr) || (!z_after->alive) || (z_after->health < z_hp_before) ||
                                   (room.kills() > kills_before);
    REQUIRE(damaged_or_killed);

    // If all human soldiers permanently die, match ends in defeat even while bots are alive
    room.damage_player_for_test(1, 200.0f); // 1st down
    room.damage_player_for_test(1, 200.0f); // 2nd down
    room.damage_player_for_test(1, 200.0f); // 3rd down -> dead
    REQUIRE_FALSE(find_player(room.build_snapshot_for(1), 1)->alive);
    REQUIRE(find_player(room.build_snapshot_for(1), bot1_id)->alive);
    REQUIRE(room.match_over());
    REQUIRE_FALSE(room.victory());
}

TEST_CASE("Server-authoritative pause freezes simulation, rejects inputs, and resumes cleanly",
          "[server][pause]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    MatchRoom room(4003, GameMode::ClearTheZone, *map, 303, registry);
    std::string err;
    REQUIRE(room.add_player(1, "P1", "idf", err));
    REQUIRE(room.add_player(2, "P2", "p90", err));
    REQUIRE(room.add_bot(1, "scout", err));

    // Cannot pause before match starts
    REQUIRE_FALSE(room.set_paused(1, true, err));

    REQUIRE(room.start_match(err));
    room.clear_enemies_for_test();
    room.set_player_position_for_test(1, {800.0f, 950.0f, 0.0f}, true);
    const std::uint32_t zid = room.spawn_enemy_at("zombie", {1200.0f, 950.0f, 0.0f}, false, true);

    // Bots or unknown IDs cannot pause
    const auto bot_id = room.build_lobby_state().players[2].player_id;
    REQUIRE_FALSE(room.set_paused(bot_id, true, err));
    REQUIRE_FALSE(room.set_paused(999, true, err));

    // Advance a few ticks first
    for (int i = 0; i < 10; ++i) {
        room.tick(1.0f / 60.0f);
    }

    const auto snap_before_pause = room.build_snapshot_for(1);
    const float p1_x_before = find_player(snap_before_pause, 1)->pos.x;
    const float z_x_before = find_entity(snap_before_pause, zid)->pos.x;
    const std::uint32_t tick_before = snap_before_pause.server_tick;
    const float elapsed_before = snap_before_pause.elapsed_sec;

    // Pause by player 1
    REQUIRE(room.set_paused(1, true, err));
    REQUIRE(room.paused());

    // Submit movement/shoot inputs while paused (must be ignored)
    room.submit_input(1, {50, 1.0f, 0.0f, InputFlags::kShoot | InputFlags::kReload, 0.0f});
    for (int i = 0; i < 60; ++i) {
        room.tick(1.0f / 60.0f);
    }

    const auto snap_while_paused = room.build_snapshot_for(1);
    REQUIRE(snap_while_paused.paused);
    REQUIRE(snap_while_paused.paused_by_player_id == 1);
    REQUIRE(snap_while_paused.server_tick == tick_before);
    REQUIRE(snap_while_paused.elapsed_sec == Catch::Approx(elapsed_before));
    REQUIRE(find_player(snap_while_paused, 1)->pos.x == Catch::Approx(p1_x_before));
    REQUIRE(find_entity(snap_while_paused, zid)->pos.x == Catch::Approx(z_x_before));

    // Unpause -> clears stale inputs, simulation resumes
    REQUIRE(room.set_paused(2, false, err));
    REQUIRE_FALSE(room.paused());

    room.tick(1.0f / 60.0f);
    const auto snap_resumed = room.build_snapshot_for(1);
    REQUIRE_FALSE(snap_resumed.paused);
    REQUIRE(snap_resumed.paused_by_player_id == 0);
    REQUIRE(snap_resumed.server_tick == tick_before + 1);
    REQUIRE(snap_resumed.elapsed_sec > elapsed_before);
    // Stale shoot/move was cleared on unpause so player 1 stayed put on first tick
    REQUIRE(find_player(snap_resumed, 1)->pos.x == Catch::Approx(p1_x_before));

    // If pausing player leaves the room while another human remains, room automatically unpauses
    REQUIRE(room.set_paused(1, true, err));
    REQUIRE(room.paused());
    room.remove_player(1);
    REQUIRE_FALSE(room.paused());
}

TEST_CASE("Initial map pickups are delayed and staggered by distance while spawn_pickup remains immediate",
          "[server][pickups]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    MatchRoom room(4004, GameMode::ClearTheZone, *map, 404, registry);
    std::string err;
    REQUIRE(room.add_player(1, "Solo", "idf", err));
    REQUIRE(room.start_match(err));

    // Replace active enemies with one distant calm zombie so ClearTheZone doesn't end during the timer test
    room.clear_enemies_for_test();
    room.spawn_enemy_at("zombie", {4500.0f, 950.0f, 0.0f}, false, false);

    // t = 0: zero pickups
    REQUIRE(room.build_snapshot_for(1).pickups.empty());

    // t = 10s: still zero pickups
    for (int i = 0; i < 100; ++i) {
        room.tick(0.1f);
    }
    REQUIRE(room.build_snapshot_for(1).pickups.empty());

    // Advance past 20s (to ~20.5s): first (nearest X) pickup appears
    for (int i = 0; i < 105; ++i) {
        room.tick(0.1f);
    }
    const auto snap_20 = room.build_snapshot_for(1);
    REQUIRE(snap_20.pickups.size() == 1);
    const float first_x = snap_20.pickups[0].x;

    // Advance past 26s (to ~26.5s): second pickup appears with larger X
    for (int i = 0; i < 60; ++i) {
        room.tick(0.1f);
    }
    const auto snap_26 = room.build_snapshot_for(1);
    REQUIRE(snap_26.pickups.size() == 2);
    REQUIRE(snap_26.pickups[1].x > first_x);
}

TEST_CASE("Zombies and AI soldiers steer around curb-adjacent obstacles without getting stuck",
          "[server][ai][navigation]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    // war_street_arena has crater2 at x=1840, y=790, half_w=96, half_d=18 (road_y_min=760 -> only 12px gap above!)
    SECTION("Multiple alerted zombies route around a curb-adjacent crater instead of wedging in the dead-end gap") {
        MatchRoom room(4005, GameMode::ClearTheZone, *map, 505, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Runner", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1600.0f, 790.0f, 0.0f}, true);
        std::vector<std::uint32_t> zids;
        for (int i = 0; i < 4; ++i) {
            zids.push_back(
                room.spawn_enemy_at("zombie", {2040.0f + static_cast<float>(i) * 26.0f, 790.0f, 0.0f}, false, true));
        }

        // Tick 4.0 seconds (240 frames) -> every zombie should route around the bottom of crater2 and clear x < 1744
        for (int i = 0; i < 240; ++i) {
            room.tick(1.0f / 60.0f);
        }

        const auto snap = room.build_snapshot_for(1);
        for (std::uint32_t zid : zids) {
            const auto* z = find_entity(snap, zid);
            REQUIRE(z != nullptr);
            REQUIRE(z->pos.x < 1744.0f);
        }
    }

    SECTION("AI bot soldiers navigate around obstacles directly between them and the leader") {
        MatchRoom room(4006, GameMode::ClearTheZone, *map, 606, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Leader", "idf", err));
        REQUIRE(room.add_bot(1, "scout", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        // Distant calm zombie so ClearTheZone stays active
        room.spawn_enemy_at("zombie", {5000.0f, 950.0f, 0.0f}, false, false);

        const auto bot_id = room.build_lobby_state().players[1].player_id;
        // Leader is to the right of crater2 (x=1840, y=790); bot starts directly to the left on the same Y
        room.set_player_position_for_test(1, {2140.0f, 790.0f, 0.0f}, true);
        room.set_player_position_for_test(bot_id, {1620.0f, 790.0f, 0.0f}, true);

        for (int i = 0; i < 180; ++i) {
            room.tick(1.0f / 60.0f);
        }

        const auto snap = room.build_snapshot_for(1);
        const auto* bot = find_player(snap, bot_id);
        REQUIRE(bot != nullptr);
        // Bot cleanly navigated past crater2's right edge (1840 + 96 = 1936)
        REQUIRE(bot->pos.x > 1940.0f);
    }
}

TEST_CASE("Loot scales with difficulty and map while keeping an ammo crate", "[server][pickups][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    auto pickup_kinds = [&](const char* map_id, Difficulty difficulty, std::uint32_t seed) {
        const MapDef* map = registry.find_map(map_id);
        REQUIRE(map != nullptr);
        MatchRoom room(6000, GameMode::ClearTheZone, *map, seed, registry, difficulty);
        std::string err;
        REQUIRE(room.add_player(1, "Solo", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {4500.0f, 950.0f, 0.0f}, false, false);
        for (int i = 0; i < 1000; ++i) room.tick(0.1f);
        std::vector<NetPickupKind> kinds;
        for (const auto& p : room.build_snapshot_for(1).pickups) kinds.push_back(p.kind);
        return kinds;
    };

    const auto easy = pickup_kinds("war_street_arena", Difficulty::Easy, 1);
    const auto normal = pickup_kinds("war_street_arena", Difficulty::Normal, 1);
    const auto nightmare = pickup_kinds("war_sunset_arena", Difficulty::Nightmare, 1);
    // Includes 1 periodic ammo resupply over the 100s solo run on top of initial map pickups.
    REQUIRE(easy.size() == 6);
    REQUIRE(normal.size() == 6);
    REQUIRE(nightmare.size() == 3);
    REQUIRE(std::count(nightmare.begin(), nightmare.end(), NetPickupKind::AmmoCrate) >= 1);

    REQUIRE(pickup_kinds("war_sunset_arena", Difficulty::Nightmare, 1) ==
            pickup_kinds("war_sunset_arena", Difficulty::Nightmare, 1));
}

TEST_CASE("Periodic ammo resupply scales with living human players and ignores bots",
          "[server][pickups][ammo]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    auto make_room = [&](std::uint32_t id, int humans, int bots) {
        auto room = std::make_unique<MatchRoom>(id, GameMode::ClearTheZone, *map, id, registry,
                                                Difficulty::Normal);
        std::string err;
        for (int i = 0; i < humans; ++i) {
            REQUIRE(room->add_player(static_cast<std::uint32_t>(i + 1), "Human", "idf", err));
        }
        for (int i = 0; i < bots; ++i) {
            REQUIRE(room->add_bot(1, "scout", err));
        }
        REQUIRE(room->start_match(err));
        return room;
    };

    auto solo = make_room(6100, 1, 0);
    auto solo_with_bots = make_room(6101, 1, 3);
    auto duo = make_room(6102, 2, 0);
    auto squad = make_room(6103, 4, 0);

    REQUIRE(solo->ammo_resupply_interval_sec() == Catch::Approx(60.0f));
    REQUIRE(solo_with_bots->ammo_resupply_interval_sec() == Catch::Approx(60.0f));
    REQUIRE(duo->ammo_resupply_interval_sec() == Catch::Approx(30.0f));
    REQUIRE(squad->ammo_resupply_interval_sec() == Catch::Approx(15.0f));

    // Solo gets first periodic crate at ~60s after initial map pickups have spawned.
    for (int i = 0; i < 599; ++i) solo->tick(0.1f);
    const std::size_t before_resupply = solo->build_snapshot_for(1).pickups.size();
    for (int i = 0; i < 2; ++i) solo->tick(0.1f);
    const auto after_resupply = solo->build_snapshot_for(1);
    REQUIRE(after_resupply.pickups.size() == before_resupply + 1);
    REQUIRE(after_resupply.pickups.back().kind == NetPickupKind::AmmoCrate);
}

TEST_CASE("Enemies spread across depth lanes and Specials flank or leap diagonally from off-lane",
          "[server][ai][flanking]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    SECTION("Common zombies fan out instead of marching in a single straight line") {
        MatchRoom room(7001, GameMode::ClearTheZone, *map, 701, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Runner", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 980.0f, 0.0f}, true);
        std::vector<std::uint32_t> zids;
        for (int i = 0; i < 6; ++i) {
            zids.push_back(
                room.spawn_enemy_at("zombie", {1520.0f + static_cast<float>(i) * 20.0f, 980.0f, 0.0f}, false, true));
        }

        for (int i = 0; i < 90; ++i) {
            room.tick(1.0f / 60.0f);
        }

        const auto snap = room.build_snapshot_for(1);
        float min_y = 1e9f;
        float max_y = -1e9f;
        for (std::uint32_t zid : zids) {
            const auto* z = find_entity(snap, zid);
            REQUIRE(z != nullptr);
            min_y = std::min(min_y, z->pos.y);
            max_y = std::max(max_y, z->pos.y);
        }
        REQUIRE((max_y - min_y) >= 45.0f);
    }

    SECTION("Jumper leaps diagonally from an off-lane side position") {
        MatchRoom room(7002, GameMode::ClearTheZone, *map, 702, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Target", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 1020.0f, 0.0f}, true);
        const std::uint32_t jid = room.spawn_enemy_at("jumper", {1200.0f, 912.0f, 0.0f}, false, true);
        const float hp_before = find_player(room.build_snapshot_for(1), 1)->health;

        bool saw_airborne = false;
        for (int i = 0; i < 240; ++i) {
            room.tick(1.0f / 60.0f);
            const auto snap = room.build_snapshot_for(1);
            const auto* j = find_entity(snap, jid);
            if (j && j->pos.z > 10.0f) {
                saw_airborne = true;
            }
        }
        REQUIRE(saw_airborne);
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health < hp_before);
    }

    SECTION("Jumper completes leap under non-lethal rifle fire") {
        MatchRoom room(7010, GameMode::ClearTheZone, *map, 710, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Shooter", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 950.0f, 0.0f}, true);
        const std::uint32_t jid = room.spawn_enemy_at("jumper", {1340.0f, 950.0f, 0.0f}, false, true);
        const float hp_before = find_player(room.build_snapshot_for(1), 1)->health;

        bool saw_high_air = false;
        bool saw_damaged_jumper = false;
        std::uint32_t seq = 1;
        for (int i = 0; i < 240; ++i) {
            const auto pre_snap = room.build_snapshot_for(1);
            const auto* p_pre = find_player(pre_snap, 1);
            const auto* j_pre = find_entity(pre_snap, jid);
            float move_y = 0.0f;
            if (i < 55 && p_pre && j_pre) {
                const float dy = j_pre->pos.y - p_pre->pos.y;
                if (std::abs(dy) > 4.0f) {
                    move_y = std::clamp(dy / 12.0f, -1.0f, 1.0f);
                }
            }
            const bool fire_now = (i == 28 || i == 50);
            room.submit_input(1, {seq++, 0.0f, move_y, fire_now ? InputFlags::kShoot : std::uint16_t{0}, 0.0f});
            room.tick(1.0f / 60.0f);
            const auto snap = room.build_snapshot_for(1);
            const auto* j = find_entity(snap, jid);
            if (j) {
                if (j->health < j->max_health) saw_damaged_jumper = true;
                if (j->pos.z > 40.0f) saw_high_air = true;
            }
        }
        REQUIRE(saw_damaged_jumper);
        REQUIRE(saw_high_air);
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health < hp_before);
    }

    SECTION("Melee shove interrupts a leaping Jumper mid-air") {
        MatchRoom room(7011, GameMode::ClearTheZone, *map, 711, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Shover", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 950.0f, 0.0f}, true);
        const std::uint32_t jid = room.spawn_enemy_at("jumper", {1220.0f, 950.0f, 0.0f}, false, true);
        const float hp_before = find_player(room.build_snapshot_for(1), 1)->health;

        bool shoved = false;
        bool interrupted = false;
        std::uint32_t seq = 1;
        for (int i = 0; i < 180; ++i) {
            const auto pre_snap = room.build_snapshot_for(1);
            const auto* j_pre = find_entity(pre_snap, jid);
            std::uint16_t flags = 0;
            if (!shoved && j_pre && j_pre->pos.z > 10.0f && (j_pre->pos.x - 1000.0f) <= 135.0f) {
                flags = InputFlags::kShove;
                shoved = true;
            }
            room.submit_input(1, {seq++, 0.0f, 0.0f, flags, 0.0f});
            room.tick(1.0f / 60.0f);
            if (flags == InputFlags::kShove) {
                const auto post_snap = room.build_snapshot_for(1);
                const auto* j_post = find_entity(post_snap, jid);
                if (j_post && j_post->anim_state != NetAnimState::Jump && j_post->vel_x > 0.0f) {
                    interrupted = true;
                }
            }
        }
        REQUIRE(shoved);
        REQUIRE(interrupted);
        const auto snap_end = room.build_snapshot_for(1);
        const auto* p1 = find_player(snap_end, 1);
        REQUIRE(p1 != nullptr);
        REQUIRE(p1->health == Catch::Approx(hp_before));
        REQUIRE_FALSE(p1->pinned);
    }

    SECTION("Jumper does not phantom-melee from 150px while on leap cooldown") {
        MatchRoom room(7012, GameMode::ClearTheZone, *map, 712, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Target", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 950.0f, 0.0f}, true);
        const std::uint32_t jid = room.spawn_enemy_at("jumper", {1150.0f, 950.0f, 0.0f}, false, true);
        const float hp_before = find_player(room.build_snapshot_for(1), 1)->health;

        for (int i = 0; i < 15; ++i) {
            room.tick(1.0f / 60.0f);
        }
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health == Catch::Approx(hp_before));

        bool saw_high_air = false;
        for (int i = 15; i < 240; ++i) {
            room.tick(1.0f / 60.0f);
            const auto snap = room.build_snapshot_for(1);
            const auto* j = find_entity(snap, jid);
            if (j && j->pos.z > 40.0f) {
                saw_high_air = true;
            }
        }
        REQUIRE(saw_high_air);
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health < hp_before);
    }

    SECTION("Jumper leaps across wide off-lane and mid-range offsets") {
        MatchRoom room(7013, GameMode::ClearTheZone, *map, 713, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Target", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 970.0f, 0.0f}, true);
        const std::uint32_t jid = room.spawn_enemy_at("jumper", {1350.0f, 810.0f, 0.0f}, false, true);
        const float hp_before = find_player(room.build_snapshot_for(1), 1)->health;

        bool saw_high_air = false;
        for (int i = 0; i < 240; ++i) {
            room.tick(1.0f / 60.0f);
            const auto snap = room.build_snapshot_for(1);
            const auto* j = find_entity(snap, jid);
            if (j && j->pos.z > 40.0f) {
                saw_high_air = true;
            }
        }
        REQUIRE(saw_high_air);
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->health < hp_before);
    }

    SECTION("Venom moves off the player's horizontal line and spits from the side") {
        MatchRoom room(7003, GameMode::ClearTheZone, *map, 703, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Target", "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();

        room.set_player_position_for_test(1, {1000.0f, 980.0f, 0.0f}, true);
        const std::uint32_t vid = room.spawn_enemy_at("venom", {1320.0f, 980.0f, 0.0f}, false, true);

        bool saw_spit_or_puddle = false;
        for (int i = 0; i < 150; ++i) {
            room.tick(1.0f / 60.0f);
            const auto snap = room.build_snapshot_for(1);
            for (const auto& pr : snap.projectiles) {
                if (pr.kind == NetProjectileKind::VenomBall) saw_spit_or_puddle = true;
            }
            for (const auto& hz : snap.hazards) {
                if (hz.kind == NetHazardKind::AcidPuddle) saw_spit_or_puddle = true;
            }
        }
        const auto snap_v = room.build_snapshot_for(1);
        const auto* v = find_entity(snap_v, vid);
        REQUIRE(v != nullptr);
        REQUIRE(std::abs(v->pos.y - 980.0f) >= 25.0f);
        REQUIRE(saw_spit_or_puddle);
    }
}

TEST_CASE("AI soldiers revive downed teammates and rescue pinned allies", "[server][bots][aid]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    SECTION("Closest AI bot sprints to and revives a downed human teammate") {
        MatchRoom room(7004, GameMode::ClearTheZone, *map, 704, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Lead", "idf", err));
        REQUIRE(room.add_bot(1, "idf", err));
        REQUIRE(room.add_bot(1, "scout", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {5000.0f, 950.0f, 0.0f}, false, false);

        const auto lobby = room.build_lobby_state();
        const std::uint32_t bot1_id = lobby.players[1].player_id;
        const std::uint32_t bot2_id = lobby.players[2].player_id;

        room.set_player_position_for_test(1, {1200.0f, 950.0f, 0.0f}, true);
        room.set_player_position_for_test(bot1_id, {950.0f, 920.0f, 0.0f}, true);
        room.set_player_position_for_test(bot2_id, {960.0f, 980.0f, 0.0f}, true);

        room.damage_player_for_test(1, 120.0f);
        REQUIRE(find_player(room.build_snapshot_for(1), 1)->downed);

        for (int i = 0; i < 360; ++i) {
            room.tick(1.0f / 60.0f);
        }

        const auto snap_revive = room.build_snapshot_for(1);
        const auto* p1 = find_player(snap_revive, 1);
        REQUIRE(p1 != nullptr);
        REQUIRE(p1->alive);
        REQUIRE_FALSE(p1->downed);
        REQUIRE(p1->health == Catch::Approx(50.0f));
    }

    SECTION("AI bot rescues a human teammate pinned by a Jumper") {
        MatchRoom room(7005, GameMode::ClearTheZone, *map, 705, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Lead", "idf", err));
        REQUIRE(room.add_bot(1, "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {5000.0f, 950.0f, 0.0f}, false, false);

        const std::uint32_t bot_id = room.build_lobby_state().players[1].player_id;
        room.set_player_position_for_test(1, {2000.0f, 950.0f, 0.0f}, true);
        room.set_player_position_for_test(bot_id, {500.0f, 950.0f, 0.0f}, true);
        const std::uint32_t jid = room.spawn_enemy_at("jumper", {2140.0f, 950.0f, 0.0f}, false, true);

        bool saw_pin = false;
        for (int i = 0; i < 420; ++i) {
            room.tick(1.0f / 60.0f);
            const auto snap = room.build_snapshot_for(1);
            if (const auto* p1 = find_player(snap, 1); p1 && p1->pinned) {
                saw_pin = true;
            }
        }
        REQUIRE(saw_pin);

        const auto snap_end = room.build_snapshot_for(1);
        const auto* p1 = find_player(snap_end, 1);
        const auto* j = find_entity(snap_end, jid);
        REQUIRE(p1 != nullptr);
        REQUIRE(p1->alive);
        REQUIRE_FALSE(p1->pinned);
        REQUIRE((j == nullptr || !j->alive));
    }
}

TEST_CASE("AI soldiers use grenades and airstrikes on clusters while respecting friendly fire",
          "[server][bots][abilities]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    SECTION("IDF bot requires > 5 enemies for Frag Grenade and hits the enlarged blast radius") {
        MatchRoom room(7006, GameMode::ClearTheZone, *map, 706, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Lead", "idf", err));
        REQUIRE(room.add_bot(1, "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {5000.0f, 950.0f, 0.0f}, false, false);

        const std::uint32_t bot_id = room.build_lobby_state().players[1].player_id;
        for (int i = 0; i < 220; ++i) {
            room.tick(1.0f / 60.0f); // Elapse initial bot_ability_cooldown
        }

        room.set_player_position_for_test(1, {1090.0f, 980.0f, 0.0f}, true);
        room.set_player_position_for_test(bot_id, {1000.0f, 950.0f, 0.0f}, true);
        for (int i = 0; i < 5; ++i) {
            room.spawn_enemy_at("zombie", {1540.0f + static_cast<float>(i) * 14.0f, 950.0f, 0.0f}, false, false);
        }

        // Exactly 5 enemies -> bot holds its Frag Grenade
        for (int i = 0; i < 10; ++i) {
            room.tick(1.0f / 60.0f);
        }
        REQUIRE(find_player(room.build_snapshot_for(1), bot_id)->frag_grenades == 2);

        // Add a 6th zombie wide in Y (+75px, outside old 62px ry, inside new 95px ry) -> bot throws Frag
        const std::uint32_t wide_zid = room.spawn_enemy_at("zombie", {1560.0f, 1025.0f, 0.0f}, false, false);
        const float wide_hp_before = find_entity(room.build_snapshot_for(1), wide_zid)->health;

        for (int i = 0; i < 120; ++i) {
            room.tick(1.0f / 60.0f);
        }
        const auto snap = room.build_snapshot_for(1);
        const auto* bot = find_player(snap, bot_id);
        REQUIRE(bot != nullptr);
        REQUIRE(bot->frag_grenades < 2);
        const auto* wide_z = find_entity(snap, wide_zid);
        REQUIRE((wide_z == nullptr || !wide_z->alive || wide_z->health < wide_hp_before));
    }

    SECTION("IDF bot withholds Frag Grenade when a human teammate is inside the blast zone") {
        MatchRoom room(7007, GameMode::ClearTheZone, *map, 707, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Lead", "idf", err));
        REQUIRE(room.add_bot(1, "idf", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {5000.0f, 950.0f, 0.0f}, false, false);
        REQUIRE(room.apply_cheat(1, {CheatAction::ToggleGodMode, "", 0}, err));

        const std::uint32_t bot_id = room.build_lobby_state().players[1].player_id;
        for (int i = 0; i < 220; ++i) {
            room.tick(1.0f / 60.0f);
        }

        room.set_player_position_for_test(bot_id, {1000.0f, 950.0f, 0.0f}, true);
        room.set_player_position_for_test(1, {1345.0f, 950.0f, 0.0f}, true);
        for (int i = 0; i < 6; ++i) {
            room.spawn_enemy_at("zombie", {1330.0f + static_cast<float>(i) * 12.0f, 950.0f, 0.0f}, false, true);
        }

        for (int i = 0; i < 90; ++i) {
            room.tick(1.0f / 60.0f);
        }
        const auto snap_bot = room.build_snapshot_for(1);
        const auto* bot = find_player(snap_bot, bot_id);
        REQUIRE(bot != nullptr);
        REQUIRE(bot->frag_grenades == 2);
    }

    SECTION("P90 bot calls Airstrike only when > 12 enemies are targeted and squad is safe") {
        MatchRoom room(7008, GameMode::ClearTheZone, *map, 708, registry);
        std::string err;
        REQUIRE(room.add_player(1, "Lead", "idf", err));
        REQUIRE(room.add_bot(1, "p90", err));
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {5000.0f, 950.0f, 0.0f}, false, false);

        const std::uint32_t p90_id = room.build_lobby_state().players[1].player_id;
        for (int i = 0; i < 220; ++i) {
            room.tick(1.0f / 60.0f);
        }

        room.set_player_position_for_test(1, {1000.0f, 950.0f, 0.0f}, true);
        room.set_player_position_for_test(p90_id, {910.0f, 920.0f, 0.0f}, true);
        for (int i = 0; i < 12; ++i) {
            room.spawn_enemy_at(
                "zombie",
                {1620.0f + static_cast<float>(i % 4) * 16.0f, 818.0f + static_cast<float>(i / 4) * 12.0f, 0.0f},
                false, false);
        }

        // Exactly 12 enemies -> P90 holds airstrike
        for (int i = 0; i < 15; ++i) {
            room.tick(1.0f / 60.0f);
        }
        REQUIRE(find_player(room.build_snapshot_for(1), p90_id)->skill_cooldown == Catch::Approx(0.0f));

        // 13th enemy (> 12) -> P90 triggers airstrike
        room.spawn_enemy_at("zombie", {1660.0f, 830.0f, 0.0f}, false, false);

        bool saw_airstrike = false;
        for (int i = 0; i < 120; ++i) {
            room.tick(1.0f / 60.0f);
            const auto snap = room.build_snapshot_for(1);
            for (const auto& pr : snap.projectiles) {
                if (pr.kind == NetProjectileKind::AirstrikeBomb) saw_airstrike = true;
            }
            if (const auto* p90 = find_player(snap, p90_id); p90 && p90->skill_cooldown > 0.0f) {
                saw_airstrike = true;
            }
        }
        REQUIRE(saw_airstrike);
    }
}
