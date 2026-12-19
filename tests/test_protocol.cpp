#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "MatchRoom.hpp"
#include "content/ContentRegistry.hpp"
#include "net/Protocol.hpp"

#include <filesystem>
#include <limits>

using namespace undying;
using namespace undying::net;

TEST_CASE("Protocol encodes and decodes all control & lobby messages cleanly", "[net][protocol]") {
    SECTION("HelloReq / HelloAck round-trip") {
        const HelloReq req{kProtocolVersion, 0x123456789ABCDEF0ULL, "Ignacio"};
        const auto bytes = encode_hello_req(req);
        REQUIRE(peek_message_type(bytes.data(), bytes.size()) == MsgType::HelloReq);
        const auto decoded = decode_hello_req(bytes.data(), bytes.size());
        REQUIRE(decoded.has_value());
        REQUIRE(decoded->protocol_version == kProtocolVersion);
        REQUIRE(decoded->manifest_hash == 0x123456789ABCDEF0ULL);
        REQUIRE(decoded->player_name == "Ignacio");

        const HelloAck ack{false, 42, "Manifest mismatch", true};
        const auto ack_bytes = encode_hello_ack(ack);
        const auto ack_dec = decode_hello_ack(ack_bytes.data(), ack_bytes.size());
        REQUIRE(ack_dec.has_value());
        REQUIRE_FALSE(ack_dec->accepted);
        REQUIRE(ack_dec->player_id == 42);
        REQUIRE(ack_dec->reject_reason == "Manifest mismatch");
        REQUIRE(ack_dec->cheats_enabled);

        const CheatCmdReq creq{CheatAction::SpawnEnemy, "witch", 2};
        const auto cheat_bytes = encode_cheat_cmd_req(creq);
        const auto cheat_dec = decode_cheat_cmd_req(cheat_bytes.data(), cheat_bytes.size());
        REQUIRE(cheat_dec.has_value());
        REQUIRE(cheat_dec->action == CheatAction::SpawnEnemy);
        REQUIRE(cheat_dec->target_id == "witch");
        REQUIRE(cheat_dec->param == 2);
    }

    SECTION("MatchListMsg, CreateMatchReq, JoinMatchReq, LobbyStateMsg round-trip") {
        MatchListMsg list;
        list.matches.push_back({1001, GameMode::Survival, "war_street_arena", 2, 4, false});
        list.matches.push_back({1002, GameMode::Campaign, "war_night_arena", 4, 4, true});
        const auto lb = encode_match_list(list);
        const auto ld = decode_match_list(lb.data(), lb.size());
        REQUIRE(ld.has_value());
        REQUIRE(ld->matches.size() == 2);
        REQUIRE(ld->matches[0].match_id == 1001);
        REQUIRE(ld->matches[0].mode == GameMode::Survival);
        REQUIRE(ld->matches[1].in_progress);

        const CreateMatchReq creq{GameMode::Campaign, "war_street_arena", 999, "scout"};
        const auto cb = encode_create_match_req(creq);
        const auto cd = decode_create_match_req(cb.data(), cb.size());
        REQUIRE(cd.has_value());
        REQUIRE(cd->seed == 999);
        REQUIRE(cd->soldier_id == "scout");

        const JoinMatchReq jreq{1001, "p90"};
        const auto jb = encode_join_match_req(jreq);
        const auto jd = decode_join_match_req(jb.data(), jb.size());
        REQUIRE(jd.has_value());
        REQUIRE(jd->match_id == 1001);
        REQUIRE(jd->soldier_id == "p90");

        LobbyStateMsg lobby{1001, GameMode::ClearTheZone, "war_street_arena", 1234, 7, true, {}};
        lobby.players.push_back({7, "Alice", "idf", true, false});
        lobby.players.push_back({8, "Bob", "p90", false, false});
        lobby.players.push_back({kBotPlayerIdBase, "AI Scout", "scout", true, true});
        const auto sb = encode_lobby_state(lobby);
        const auto sd = decode_lobby_state(sb.data(), sb.size());
        REQUIRE(sd.has_value());
        REQUIRE(sd->match_id == 1001);
        REQUIRE(sd->started);
        REQUIRE(sd->players.size() == 3);
        REQUIRE(sd->players[0].name == "Alice");
        REQUIRE_FALSE(sd->players[0].is_bot);
        REQUIRE(sd->players[1].soldier_id == "p90");
        REQUIRE(sd->players[2].is_bot);
        REQUIRE(is_bot_player_id(sd->players[2].player_id));

        const LobbyBotReq bot_add{true, "scout", 0};
        const auto bab = encode_lobby_bot_req(bot_add);
        REQUIRE(peek_message_type(bab.data(), bab.size()) == MsgType::LobbyBotReq);
        const auto bad = decode_lobby_bot_req(bab.data(), bab.size());
        REQUIRE(bad.has_value());
        REQUIRE(bad->add);
        REQUIRE(bad->soldier_id == "scout");
        REQUIRE(bad->bot_player_id == 0);

        const LobbyBotReq bot_rem{false, "", kBotPlayerIdBase + 2};
        const auto brb = encode_lobby_bot_req(bot_rem);
        const auto brd = decode_lobby_bot_req(brb.data(), brb.size());
        REQUIRE(brd.has_value());
        REQUIRE_FALSE(brd->add);
        REQUIRE(brd->bot_player_id == kBotPlayerIdBase + 2);

        const PauseReq preq{true};
        const auto pb = encode_pause_req(preq);
        REQUIRE(peek_message_type(pb.data(), pb.size()) == MsgType::PauseReq);
        const auto pd = decode_pause_req(pb.data(), pb.size());
        REQUIRE(pd.has_value());
        REQUIRE(pd->paused);

        const CreateMatchReq dcreq{GameMode::Campaign, "war_sunset_arena", 7, "idf", Difficulty::Nightmare};
        const auto dcb = encode_create_match_req(dcreq);
        const auto dcd = decode_create_match_req(dcb.data(), dcb.size());
        REQUIRE(dcd.has_value());
        REQUIRE(dcd->difficulty == Difficulty::Nightmare);

        MatchSummary dsum{1003, GameMode::Survival, "war_sunset_arena", 3, 4, false, Difficulty::Hard};
        MatchListMsg dlist;
        dlist.matches.push_back(dsum);
        const auto dlb = encode_match_list(dlist);
        const auto dld = decode_match_list(dlb.data(), dlb.size());
        REQUIRE(dld.has_value());
        REQUIRE(dld->matches[0].difficulty == Difficulty::Hard);

        LobbyStateMsg dlobby;
        dlobby.match_id = 5;
        dlobby.difficulty = Difficulty::Easy;
        const auto lob = encode_lobby_state(dlobby);
        const auto lod = decode_lobby_state(lob.data(), lob.size());
        REQUIRE(lod.has_value());
        REQUIRE(lod->difficulty == Difficulty::Easy);

        REQUIRE(kProtocolVersion == 8);
        auto bad_difficulty = dcb;
        REQUIRE_FALSE(bad_difficulty.empty());
        if (!bad_difficulty.empty()) {
            bad_difficulty.back() = 9; // difficulty is the final byte; 9 is out of range
        }
        const auto bad_decoded = decode_create_match_req(bad_difficulty.data(), bad_difficulty.size());
        REQUIRE(bad_decoded.has_value());
        REQUIRE(bad_decoded->difficulty == Difficulty::Normal);
    }
}

TEST_CASE("Protocol encodes and decodes inputs, snapshots, and combat events", "[net][protocol]") {
    const ClientInputMsg inp{55, -0.75f, 0.5f, InputFlags::kSprint | InputFlags::kShoot, 0.8f};
    const auto ib = encode_client_input(inp);
    const auto id = decode_client_input(ib.data(), ib.size());
    REQUIRE(id.has_value());
    REQUIRE(id->input_seq == 55);
    REQUIRE(id->move_x == Catch::Approx(-0.75f));
    REQUIRE(id->move_y == Catch::Approx(0.5f));
    REQUIRE(id->flags == (InputFlags::kSprint | InputFlags::kShoot));
    REQUIRE(id->throw_charge == Catch::Approx(0.8f));

    WorldSnapshotMsg snap;
    snap.match_id = 42;
    snap.server_tick = 120;
    snap.last_input_seq = 55;
    snap.elapsed_sec = 2.0f;
    snap.kills = 3;
    snap.bullets_fired = 60;
    snap.paused = true;
    snap.paused_by_player_id = 7;
    NetEntityState e1{};
    e1.entity_id = 1;
    e1.owner_player_id = 7;
    e1.kind = NetEntityKind::Soldier;
    e1.content_id = 1;
    e1.pos = {400.0f, 950.0f, 0.0f};
    e1.vel_x = 240.0f;
    e1.facing_right = true;
    e1.anim_state = NetAnimState::Run;
    e1.health = 85.0f;
    e1.max_health = 100.0f;
    e1.temp_health = 15.0f;
    e1.mag_ammo = 45;
    e1.reserve_ammo = 200;
    e1.hit_flash = 0.25f;
    e1.consumable = NetConsumableKind::Medkit;
    e1.alive = true;

    NetEntityState e2{};
    e2.entity_id = 2;
    e2.kind = NetEntityKind::Enemy;
    e2.content_id = 2;
    e2.pos = {720.0f, 960.0f, 48.0f};
    e2.vel_x = -180.0f;
    e2.facing_right = false;
    e2.anim_state = NetAnimState::Jump;
    e2.health = 50.0f;
    e2.max_health = 90.0f;
    e2.hit_flash = 1.0f;
    e2.alive = true;

    snap.entities.push_back(e1);
    snap.entities.push_back(e2);
    snap.projectiles.push_back({9, NetProjectileKind::FragGrenade, {510.0f, 955.0f, 92.0f}});
    snap.pickups.push_back({4, NetPickupKind::AmmoCrate, 600.0f, 950.0f});

    const auto sb = encode_world_snapshot(snap);
    const auto sd = decode_world_snapshot(sb.data(), sb.size());
    REQUIRE(sd.has_value());
    REQUIRE(sd->match_id == 42);
    REQUIRE(sd->server_tick == 120);
    REQUIRE(sd->kills == 3);
    REQUIRE(sd->paused);
    REQUIRE(sd->paused_by_player_id == 7);
    REQUIRE(sd->entities.size() == 2);
    REQUIRE(sd->entities[0].facing_right);
    REQUIRE(sd->entities[0].mag_ammo == 45);
    REQUIRE(sd->entities[1].pos.z == Catch::Approx(48.0f));
    REQUIRE(sd->projectiles.size() == 1);
    REQUIRE(sd->projectiles[0].kind == NetProjectileKind::FragGrenade);

    const CombatEventMsg ev{CombatEventKind::Shot, {450.0f, 950.0f, 64.0f}, 900.0f, 54.0f, 1};
    const auto eb = encode_combat_event(ev);
    const auto ed = decode_combat_event(eb.data(), eb.size());
    REQUIRE(ed.has_value());
    REQUIRE(ed->kind == CombatEventKind::Shot);
    REQUIRE(ed->target_x == Catch::Approx(900.0f));
    REQUIRE(ed->flags == 1);
}

TEST_CASE("Protocol safely rejects empty, truncated, or corrupted buffers", "[net][protocol]") {
    REQUIRE_FALSE(peek_message_type(nullptr, 0).has_value());
    const std::uint8_t bad_type[] = {250};
    REQUIRE_FALSE(peek_message_type(bad_type, 1).has_value());

    const auto full = encode_hello_req({kProtocolVersion, 42, "Survivor"});
    for (std::size_t trunc = 0; trunc < full.size(); ++trunc) {
        REQUIRE_FALSE(decode_hello_req(full.data(), trunc).has_value());
    }

    // Out-of-range enum bytes must be rejected
    auto bad_create = encode_create_match_req({GameMode::Survival, "war_street_arena", 1, "idf"});
    bad_create[1] = 99; // invalid GameMode
    REQUIRE_FALSE(decode_create_match_req(bad_create.data(), bad_create.size()).has_value());

    auto bad_cheat = encode_cheat_cmd_req({CheatAction::ToggleGodMode, "", 0});
    bad_cheat[1] = 200; // invalid CheatAction
    REQUIRE_FALSE(decode_cheat_cmd_req(bad_cheat.data(), bad_cheat.size()).has_value());

    // Non-finite floats in ClientInputMsg (NaN / Inf) must be rejected
    const auto nan_input = encode_client_input({1, 0.0f, 0.0f, InputFlags::kThrowRelease,
                                                std::numeric_limits<float>::quiet_NaN()});
    REQUIRE_FALSE(decode_client_input(nan_input.data(), nan_input.size()).has_value());

    const auto inf_input = encode_client_input({2, std::numeric_limits<float>::infinity(), 0.0f, 0, 0.0f});
    REQUIRE_FALSE(decode_client_input(inf_input.data(), inf_input.size()).has_value());
}

TEST_CASE("Authoritative MatchRoom enforces lobby rules and simulates player movement & shooting", "[server][match]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    server::MatchRoom room(1001, GameMode::ClearTheZone, *map, 77, registry);
    std::string err;
    REQUIRE(room.add_player(1, "Host", "idf", err));
    REQUIRE(room.add_player(2, "Guest", "scout", err));
    REQUIRE(room.host_player_id() == 1);

    // Non-host cannot start match
    REQUIRE_FALSE(room.update_player(2, {"scout", false, true}, err));
    REQUIRE_FALSE(room.started());

    // Host cannot start match until ALL players are ready
    REQUIRE_FALSE(room.update_player(1, {"idf", true, true}, err));
    REQUIRE_FALSE(room.started());

    // Once Guest also readies up, Host can start the match
    REQUIRE(room.update_player(2, {"scout", true, false}, err));
    REQUIRE(room.update_player(1, {"idf", true, true}, err));
    REQUIRE(room.started());

    const auto snap0 = room.build_snapshot_for(1);
    REQUIRE(snap0.match_id == 1001);
    float start_x = 0.0f;
    for (const auto& e : snap0.entities) {
        if (e.owner_player_id == 1) start_x = e.pos.x;
    }
    REQUIRE(start_x > 0.0f);

    // Move right while sprinting for 0.5s (30 ticks at 60 Hz)
    room.submit_input(1, {1, 1.0f, 0.0f, InputFlags::kSprint, 0.0f});
    for (int i = 0; i < 30; ++i) {
        room.tick(1.0f / 60.0f);
    }

    const auto snap1 = room.build_snapshot_for(1);
    REQUIRE(snap1.server_tick == 30);
    REQUIRE(snap1.last_input_seq == 1);
    float moved_x = 0.0f;
    for (const auto& e : snap1.entities) {
        if (e.owner_player_id == 1) moved_x = e.pos.x;
    }
    REQUIRE(moved_x > start_x + 150.0f);
}

TEST_CASE("Lobby and summary expose the match difficulty", "[net][protocol][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_night_arena");
    REQUIRE(map != nullptr);

    server::MatchRoom room(3001, GameMode::Survival, *map, 5, registry, Difficulty::Hard);
    std::string err;
    REQUIRE(room.add_player(1, "Host", "idf", err));
    REQUIRE(room.build_lobby_state().difficulty == Difficulty::Hard);
    REQUIRE(room.build_summary().difficulty == Difficulty::Hard);
}

TEST_CASE("GameMode descriptions are non-empty, distinct, and safe on unknown values", "[net][protocol]") {
    const auto ctz = game_mode_description(GameMode::ClearTheZone);
    const auto surv = game_mode_description(GameMode::Survival);
    const auto camp = game_mode_description(GameMode::Campaign);

    REQUIRE_FALSE(ctz.empty());
    REQUIRE_FALSE(surv.empty());
    REQUIRE_FALSE(camp.empty());
    REQUIRE(ctz != surv);
    REQUIRE(ctz != camp);
    REQUIRE(surv != camp);
    REQUIRE(game_mode_description(static_cast<GameMode>(99)).empty());
}
