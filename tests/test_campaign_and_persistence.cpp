#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "GameServer.hpp"
#include "LeaderboardStore.hpp"
#include "MatchRoom.hpp"
#include "content/ContentRegistry.hpp"
#include "net/LocalIp.hpp"
#include "net/Protocol.hpp"
#include "world/CampaignGenerator.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace undying;
using namespace undying::net;
using namespace undying::server;

namespace {

const NetEntityState* find_player(const WorldSnapshotMsg& snap, std::uint32_t pid) {
    for (const auto& e : snap.entities) {
        if (e.owner_player_id == pid) return &e;
    }
    return nullptr;
}

} // namespace

TEST_CASE("CampaignGenerator deterministically stitches seeded chunks with safe room and extraction", "[world][campaign]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* base = registry.find_map("war_street_arena");
    REQUIRE(base != nullptr);

    const auto c1 = CampaignGenerator::generate(registry, *base, 12345, 3);
    const auto c2 = CampaignGenerator::generate(registry, *base, 12345, 3);
    const auto c3 = CampaignGenerator::generate(registry, *base, 98765, 3);

    REQUIRE(c1.spans.size() == 5); // safe_room_start + 3 middle + extraction_finale
    REQUIRE(c1.spans.front().role == "safe_room_start");
    REQUIRE(c1.spans.back().role == "extraction_finale");
    REQUIRE(c1.stitched_map.music_calm_playlist_id == base->music_calm_playlist_id);
    REQUIRE(c1.stitched_map.music_horde_playlist_id == base->music_horde_playlist_id);
    REQUIRE(c1.stitched_map.width == Catch::Approx(c2.stitched_map.width));
    REQUIRE(c1.extraction_trigger_x == Catch::Approx(c2.extraction_trigger_x));
    REQUIRE(c1.loot_anchors.size() == c2.loot_anchors.size());
    for (std::size_t i = 0; i < c1.spans.size(); ++i) {
        REQUIRE(c1.spans[i].chunk_id == c2.spans[i].chunk_id);
    }

    // Different seed should vary loot anchor layout
    REQUIRE_FALSE(c1.loot_anchors.empty());
    bool any_diff = false;
    for (std::size_t i = 0; i < std::min(c1.loot_anchors.size(), c3.loot_anchors.size()); ++i) {
        if (std::abs(c1.loot_anchors[i].y - c3.loot_anchors[i].y) > 0.1f) {
            any_diff = true;
        }
    }
    REQUIRE(any_diff);
}

TEST_CASE("Campaign chokepoint count follows map threat", "[world][campaign][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    const auto count_chokepoints = [&](const char* map_id) {
        const MapDef* base = registry.find_map(map_id);
        REQUIRE(base != nullptr);
        const auto gen = CampaignGenerator::generate(registry, *base, 4242, 5);
        return std::count_if(gen.spans.begin(), gen.spans.end(),
                             [](const auto& s) { return s.role == "chokepoint"; });
    };

    REQUIRE(count_chokepoints("war_street_arena") == 0);
    REQUIRE(count_chokepoints("war_night_arena") == 1);
    REQUIRE(count_chokepoints("war_industrial_arena") == 1);
    REQUIRE(count_chokepoints("war_sunset_arena") == 2);
}

TEST_CASE("Pickups, Medkits, Pain Pills temp HP, and Campaign Extraction Victory", "[server][campaign][loot]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* base = registry.find_map("war_street_arena");
    REQUIRE(base != nullptr);

    MatchRoom room(3001, GameMode::Campaign, *base, 777, registry);
    std::string err;
    REQUIRE(room.add_player(1, "Alpha", "idf", err));
    REQUIRE(room.start_match(err));
    room.clear_enemies_for_test();

    // Place player next to a PainPills pickup, hurt them, pick up pills, use them [H], verify temp HP absorbs damage
    room.set_player_position_for_test(1, {800.0f, 960.0f, 0.0f}, true);
    room.damage_player_for_test(1, 50.0f);
    room.spawn_pickup(NetPickupKind::PainPills, 810.0f, 960.0f);

    room.submit_input(1, {1, 0.0f, 0.0f, InputFlags::kInteract, 0.0f});
    room.tick(1.0f / 60.0f);
    REQUIRE(find_player(room.build_snapshot_for(1), 1)->consumable == NetConsumableKind::PainPills);

    room.submit_input(1, {2, 0.0f, 0.0f, InputFlags::kHealSelf, 0.0f});
    room.tick(1.0f / 60.0f);
    const auto snap_pills = room.build_snapshot_for(1);
    const auto* after_pills = find_player(snap_pills, 1);
    REQUIRE(after_pills->consumable == NetConsumableKind::None);
    REQUIRE(after_pills->temp_health > 45.0f);

    // 20 damage is fully absorbed by temp_health without lowering real health (50.0)
    room.damage_player_for_test(1, 20.0f);
    const auto snap_hit = room.build_snapshot_for(1);
    const auto* after_hit = find_player(snap_hit, 1);
    REQUIRE(after_hit->health == Catch::Approx(50.0f));
    REQUIRE(after_hit->temp_health < 35.0f);

    // Pick up Medkit and heal self -> recovers 80% of missing HP (50 + 40 = 90)
    room.spawn_pickup(NetPickupKind::Medkit, 810.0f, 960.0f);
    room.submit_input(1, {3, 0.0f, 0.0f, InputFlags::kInteract, 0.0f});
    room.tick(1.0f / 60.0f);
    room.submit_input(1, {4, 0.0f, 0.0f, InputFlags::kHealSelf, 0.0f});
    room.tick(1.0f / 60.0f);
    REQUIRE(find_player(room.build_snapshot_for(1), 1)->health == Catch::Approx(90.0f));

    // Move to Extraction Zone -> triggers holdout; survive countdown -> Campaign Victory!
    room.set_player_position_for_test(1, {room.extraction_trigger_x() + 20.0f, 960.0f, 0.0f}, true);
    room.submit_input(1, {5, 0.0f, 0.0f, 0, 0.0f});
    room.tick(0.1f);
    REQUIRE(room.build_snapshot_for(1).extraction_active);

    room.clear_enemies_for_test();
    for (int i = 0; i < 250; ++i) {
        room.tick(0.1f);
        room.clear_enemies_for_test();
        if (room.match_over()) break;
    }
    REQUIRE(room.match_over());
    REQUIRE(room.victory());
}

TEST_CASE("LeaderboardStore separates modes, excludes non-Survival defeats, and ranks Survival vs Clears properly",
          "[server][persistence]") {
    const std::filesystem::path tmp_file =
        std::filesystem::temp_directory_path() / "undying_test_survival_leaderboard.yaml";
    std::filesystem::remove(tmp_file);

    {
        LeaderboardStore store(tmp_file);
        REQUIRE(store.load());

        // Survival: longest survival time wins; every run qualifies even without victory
        const auto r1 = store.record_run({"Squad A", GameMode::Survival, false, 120.5f, 45, 900, 1});
        REQUIRE(r1.rank_time == 1);
        REQUIRE(r1.rank_kills == 1);
        REQUIRE(r1.rank_bullets == 1);

        const auto r2 = store.record_run({"Squad B", GameMode::Survival, false, 85.0f, 70, 500, 2});
        REQUIRE(r2.rank_time == 2);
        REQUIRE(r2.rank_kills == 1);
        REQUIRE(r2.rank_bullets == 2);

        const auto r3 = store.record_run({"Squad C", GameMode::Survival, false, 210.0f, 60, 1500, 3});
        REQUIRE(r3.rank_time == 1);
        REQUIRE(r3.rank_kills == 2);
        REQUIRE(r3.rank_bullets == 1);

        // Clear the Zone & Campaign: fast defeats must NOT qualify or beat real clears!
        const auto wipe = store.record_run({"FastWipe", GameMode::ClearTheZone, false, 12.0f, 3, 40, 4});
        REQUIRE(wipe.rank_time == 0);
        REQUIRE(wipe.rank_kills == 0);
        REQUIRE(wipe.rank_bullets == 0);

        const auto camp_wipe = store.record_run({"CampWipe", GameMode::Campaign, false, 15.0f, 2, 30, 5});
        REQUIRE(camp_wipe.rank_time == 0);

        // Clear the Zone victories: fastest completion time ranks #1
        const auto c1 = store.record_run({"SlowWinners", GameMode::ClearTheZone, true, 95.0f, 40, 800, 6});
        REQUIRE(c1.rank_time == 1);
        const auto c2 = store.record_run({"SpeedRunners", GameMode::ClearTheZone, true, 62.0f, 35, 650, 7});
        REQUIRE(c2.rank_time == 1);
        REQUIRE(c2.rank_kills == 2);
    }

    // Reload fresh from disk and verify exact order of per-mode leaderboards
    {
        LeaderboardStore reloaded(tmp_file);
        REQUIRE(reloaded.load());
        REQUIRE(reloaded.total_runs() == 5); // 3 Survival + 2 Clear the Zone wins (2 wipes excluded)

        const auto lb = reloaded.build_leaderboards(5);
        REQUIRE(lb.survival.top_time.size() == 3);
        REQUIRE(lb.survival.top_time[0].squad_names == "Squad C");
        REQUIRE(lb.survival.top_kills[0].squad_names == "Squad B");
        REQUIRE(lb.survival.top_bullets[0].squad_names == "Squad C");

        REQUIRE(lb.clear_the_zone.top_time.size() == 2);
        REQUIRE(lb.clear_the_zone.top_time[0].squad_names == "SpeedRunners");
        REQUIRE(lb.clear_the_zone.top_time[1].squad_names == "SlowWinners");
        REQUIRE(lb.clear_the_zone.top_kills[0].squad_names == "SlowWinners");

        REQUIRE(lb.campaign.top_time.empty());

        // Verify network protocol round-trip of MatchResultMsg with all mode leaderboards
        MatchResultMsg res{GameMode::ClearTheZone, true, 62.0f, 35, 650, 1, 2, 2, lb};
        const auto bytes = encode_match_result(res);
        const auto dec = decode_match_result(bytes.data(), bytes.size());
        REQUIRE(dec.has_value());
        REQUIRE(dec->rank_time == 1);
        REQUIRE(dec->rank_kills == 2);
        REQUIRE(dec->leaderboards.survival.top_kills[0].squad_names == "Squad B");
        REQUIRE(dec->leaderboards.clear_the_zone.top_time[0].squad_names == "SpeedRunners");
    }

    // Corrupted YAML recovers cleanly without throwing
    {
        std::ofstream ofs(tmp_file, std::ios::trunc);
        ofs << ":::not_valid_yaml[[[\n";
    }
    {
        LeaderboardStore corrupt_store(tmp_file);
        REQUIRE_FALSE(corrupt_store.load());
        REQUIRE(corrupt_store.total_runs() == 0);
    }

    std::filesystem::remove(tmp_file);
}

TEST_CASE("Embedded GameServer binds without reinitializing ENet and handles loopback handshake", "[server][embedded]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    const auto tmp_dir = std::filesystem::temp_directory_path() / "undying_embedded_server_test";
    std::filesystem::remove_all(tmp_dir);
    std::filesystem::create_directories(tmp_dir);

    REQUIRE(enet_initialize() == 0);
    {
        GameServer server(registry, tmp_dir);
        std::uint16_t bound_port = 0;
        for (std::uint16_t port = 17777; port < 17800; ++port) {
            if (server.start(port, /*initialize_enet=*/false)) {
                bound_port = server.bound_port();
                break;
            }
        }
        REQUIRE(bound_port != 0);

        ENetHost* client = enet_host_create(nullptr, 1, 2, 0, 0);
        REQUIRE(client != nullptr);

        ENetAddress addr{};
        REQUIRE(enet_address_set_host(&addr, "127.0.0.1") == 0);
        addr.port = bound_port;

        ENetPeer* peer = enet_host_connect(client, &addr, 2, 0);
        REQUIRE(peer != nullptr);

        bool connected = false;
        bool handshake_accepted = false;
        std::uint32_t assigned_player_id = 0;
        for (int i = 0; i < 200 && !handshake_accepted; ++i) {
            server.step(1.0f / 60.0f);
            ENetEvent ev{};
            while (enet_host_service(client, &ev, 2) > 0) {
                if (ev.type == ENET_EVENT_TYPE_CONNECT) {
                    connected = true;
                    const auto hello = encode_hello_req({kProtocolVersion, registry.manifest_hash(), "EmbeddedTester"});
                    ENetPacket* pkt = enet_packet_create(hello.data(), hello.size(), ENET_PACKET_FLAG_RELIABLE);
                    REQUIRE(enet_peer_send(peer, kChannelReliable, pkt) == 0);
                    enet_host_flush(client);
                } else if (ev.type == ENET_EVENT_TYPE_RECEIVE) {
                    if (auto type = peek_message_type(ev.packet->data, ev.packet->dataLength);
                        type && *type == MsgType::HelloAck) {
                        const auto ack = decode_hello_ack(ev.packet->data, ev.packet->dataLength);
                        REQUIRE(ack.has_value());
                        handshake_accepted = ack->accepted;
                        assigned_player_id = ack->player_id;
                    }
                    enet_packet_destroy(ev.packet);
                }
            }
        }

        REQUIRE(connected);
        REQUIRE(handshake_accepted);
        REQUIRE(assigned_player_id >= 1);

        enet_peer_disconnect_now(peer, 0);
        enet_host_destroy(client);
        server.stop();
    }
    // ENet should still be initialized because the embedded server did not own it.
    ENetHost* probe = enet_host_create(nullptr, 1, 2, 0, 0);
    REQUIRE(probe != nullptr);
    enet_host_destroy(probe);
    enet_deinitialize();

    std::filesystem::remove_all(tmp_dir);
}

TEST_CASE("LocalIp classifies LAN IPv4 ranges and returns safe result", "[client][net]") {
    using undying::client::detect_local_lan_ipv4;
    using undying::client::is_private_lan_ipv4;
    using undying::client::is_usable_lan_ipv4;

    auto ipv4 = [](std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
        return (a << 24) | (b << 16) | (c << 8) | d;
    };

    REQUIRE(is_usable_lan_ipv4(ipv4(192, 168, 1, 42)));
    REQUIRE(is_private_lan_ipv4(ipv4(192, 168, 1, 42)));
    REQUIRE(is_usable_lan_ipv4(ipv4(10, 0, 0, 5)));
    REQUIRE(is_private_lan_ipv4(ipv4(10, 0, 0, 5)));
    REQUIRE(is_usable_lan_ipv4(ipv4(172, 16, 0, 1)));
    REQUIRE(is_private_lan_ipv4(ipv4(172, 16, 0, 1)));
    REQUIRE(is_usable_lan_ipv4(ipv4(172, 31, 255, 1)));
    REQUIRE(is_private_lan_ipv4(ipv4(172, 31, 255, 1)));

    REQUIRE(is_usable_lan_ipv4(ipv4(172, 15, 0, 1)));
    REQUIRE_FALSE(is_private_lan_ipv4(ipv4(172, 15, 0, 1)));
    REQUIRE(is_usable_lan_ipv4(ipv4(172, 32, 0, 1)));
    REQUIRE_FALSE(is_private_lan_ipv4(ipv4(172, 32, 0, 1)));
    REQUIRE(is_usable_lan_ipv4(ipv4(8, 8, 8, 8)));
    REQUIRE_FALSE(is_private_lan_ipv4(ipv4(8, 8, 8, 8)));

    REQUIRE_FALSE(is_usable_lan_ipv4(ipv4(0, 0, 0, 0)));
    REQUIRE_FALSE(is_usable_lan_ipv4(ipv4(127, 0, 0, 1)));
    REQUIRE_FALSE(is_usable_lan_ipv4(ipv4(169, 254, 1, 10)));
    REQUIRE_FALSE(is_usable_lan_ipv4(ipv4(224, 0, 0, 1)));

    const std::string detected = detect_local_lan_ipv4();
    if (!detected.empty()) {
        REQUIRE(detected.rfind("127.", 0) != 0);
        REQUIRE(detected.rfind("169.254.", 0) != 0);
        REQUIRE(detected.find('.') != std::string::npos);
    }
}
