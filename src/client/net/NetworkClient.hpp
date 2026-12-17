#pragma once

#include "net/Protocol.hpp"

#include <enet/enet.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace undying::client {

enum class ConnectionState : std::uint8_t {
    Disconnected = 0,
    Connecting,
    Handshaking,
    Connected,
};

/// Non-blocking ENet multiplayer client handling handshake, lobby messages,
/// unreliable input streaming, and snapshot/combat-event reception.
class NetworkClient {
public:
    NetworkClient() = default;
    ~NetworkClient();

    NetworkClient(const NetworkClient&) = delete;
    NetworkClient& operator=(const NetworkClient&) = delete;
    NetworkClient(NetworkClient&&) = delete;
    NetworkClient& operator=(NetworkClient&&) = delete;

    bool connect(std::string_view host, std::uint16_t port, std::uint64_t manifest_hash, std::string player_name);
    void disconnect();
    void poll();

    void request_match_list();
    void request_leaderboards();
    void create_match(net::GameMode mode, std::string_view map_id, std::uint32_t seed, std::string_view soldier_id,
                      net::Difficulty difficulty = net::Difficulty::Normal);
    void join_match(std::uint32_t match_id, std::string_view soldier_id);
    void leave_match();
    void update_lobby(std::string_view soldier_id, bool ready, bool request_start);
    void add_bot(std::string_view soldier_id);
    void remove_bot(std::uint32_t bot_player_id);
    void set_paused(bool paused);
    void send_input(const net::ClientInputMsg& input);
    void send_cheat(const net::CheatCmdReq& cmd);

    ConnectionState state() const noexcept { return state_; }
    bool is_connected() const noexcept { return state_ == ConnectionState::Connected; }
    std::uint32_t player_id() const noexcept { return player_id_; }
    bool server_cheats_enabled() const noexcept { return server_cheats_enabled_; }
    std::uint32_t ping_ms() const noexcept { return peer_ ? peer_->roundTripTime : 0; }
    const std::string& last_error() const noexcept { return last_error_; }
    void clear_error() { last_error_.clear(); }

    const std::vector<net::MatchSummary>& match_list() const noexcept { return match_list_; }
    const std::optional<net::LobbyStateMsg>& lobby_state() const noexcept { return lobby_state_; }
    const std::optional<net::WorldSnapshotMsg>& latest_snapshot() const noexcept { return latest_snapshot_; }
    const std::optional<net::LeaderboardsMsg>& leaderboards() const noexcept { return leaderboards_; }
    const std::optional<net::MatchResultMsg>& match_result() const noexcept { return match_result_; }
    std::uint64_t snapshot_counter() const noexcept { return snapshot_counter_; }

    std::vector<net::CombatEventMsg> drain_combat_events();

private:
    void send_packet(const std::vector<std::uint8_t>& bytes, bool reliable);
    void handle_packet(const std::uint8_t* data, std::size_t size);

    ENetHost* host_ = nullptr;
    ENetPeer* peer_ = nullptr;
    ConnectionState state_ = ConnectionState::Disconnected;

    std::uint64_t manifest_hash_ = 0;
    std::string player_name_;
    std::uint32_t player_id_ = 0;
    bool server_cheats_enabled_ = false;
    std::string last_error_;

    std::vector<net::MatchSummary> match_list_;
    std::optional<net::LobbyStateMsg> lobby_state_;
    std::optional<net::WorldSnapshotMsg> latest_snapshot_;
    std::optional<net::LeaderboardsMsg> leaderboards_;
    std::optional<net::MatchResultMsg> match_result_;
    std::uint64_t snapshot_counter_ = 0;
    std::vector<net::CombatEventMsg> combat_events_;
};

} // namespace undying::client
