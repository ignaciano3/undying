#pragma once

#include "LeaderboardStore.hpp"
#include "MatchRoom.hpp"
#include "content/ContentRegistry.hpp"
#include "net/Protocol.hpp"

#include <enet/enet.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace undying::server {

/// ENet-based authoritative multiplayer server hosting multiple concurrent MatchRooms.
class GameServer {
public:
    explicit GameServer(const ContentRegistry& registry, std::filesystem::path persistence_dir_override = {});
    ~GameServer();

    GameServer(const GameServer&) = delete;
    GameServer& operator=(const GameServer&) = delete;
    GameServer(GameServer&&) = delete;
    GameServer& operator=(GameServer&&) = delete;

    bool start(std::uint16_t port_override = 0, bool initialize_enet = true);
    void stop();

    /// Pumps network events once and advances fixed-timestep simulations.
    void step(float dt_sec);

    /// Blocking server loop until `running` becomes false.
    void run_loop(std::atomic<bool>& running);

    std::uint16_t bound_port() const noexcept { return bound_port_; }
    std::size_t active_match_count() const noexcept { return matches_.size(); }
    std::size_t connected_client_count() const noexcept { return sessions_.size(); }

private:
    struct ClientSession {
        ENetPeer* peer = nullptr;
        std::uint32_t player_id = 0;
        std::string name;
        bool handshake_ok = false;
        std::uint32_t match_id = 0;
    };

    void handle_packet(ENetPeer* peer, const std::uint8_t* data, std::size_t size);
    void on_hello_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size);
    void on_list_matches_req(ENetPeer* peer);
    void on_create_match_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size);
    void on_join_match_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size);
    void on_leave_match_req(ClientSession& sess);
    void on_lobby_update_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size);
    void on_client_input_msg(ClientSession& sess, const std::uint8_t* data, std::size_t size);
    void on_cheat_cmd_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size);
    void on_lobby_bot_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size);
    void on_pause_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size);

    void handle_disconnect(ENetPeer* peer);
    void remove_player_from_match(std::uint32_t match_id, std::uint32_t player_id);

    void send_packet(ENetPeer* peer, const std::vector<std::uint8_t>& bytes, bool reliable);
    void send_error(ENetPeer* peer, const std::string& msg);
    void broadcast_lobby_state(const MatchRoom& room);
    void broadcast_snapshots_and_events(MatchRoom& room, bool send_snapshots);
    void dispatch_match_result_if_needed(MatchRoom& room);

    ClientSession* find_session(ENetPeer* peer);
    ClientSession* find_session_by_player(std::uint32_t player_id);
    MatchRoom* find_match(std::uint32_t match_id);

    const ContentRegistry& registry_;
    LeaderboardStore leaderboards_;
    ENetHost* host_ = nullptr;
    bool enet_initialized_ = false;
    std::uint16_t bound_port_ = 0;

    std::uint32_t next_player_id_ = 1;
    std::uint32_t next_match_id_ = 1001;

    float sim_accumulator_ = 0.0f;
    float snapshot_accumulator_ = 0.0f;

    std::unordered_map<ENetPeer*, ClientSession> sessions_;
    std::unordered_map<std::uint32_t, std::unique_ptr<MatchRoom>> matches_;
};

} // namespace undying::server
