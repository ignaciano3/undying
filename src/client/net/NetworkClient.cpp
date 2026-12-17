#include "net/NetworkClient.hpp"

#include <SDL3/SDL_log.h>

namespace undying::client {

NetworkClient::~NetworkClient() {
    disconnect();
}

bool NetworkClient::connect(std::string_view host, std::uint16_t port, std::uint64_t manifest_hash,
                            std::string player_name) {
    disconnect();
    last_error_.clear();

    host_ = enet_host_create(nullptr, 1, 2, 0, 0);
    if (!host_) {
        last_error_ = "Failed to create ENet client host.";
        return false;
    }

    ENetAddress address{};
    if (enet_address_set_host(&address, std::string(host).c_str()) != 0) {
        last_error_ = "Could not resolve host '" + std::string(host) + "'.";
        disconnect();
        return false;
    }
    address.port = port;

    peer_ = enet_host_connect(host_, &address, 2, 0);
    if (!peer_) {
        last_error_ = "No ENet peer available for connection.";
        disconnect();
        return false;
    }

    manifest_hash_ = manifest_hash;
    player_name_ = std::move(player_name);
    state_ = ConnectionState::Connecting;
    return true;
}

void NetworkClient::disconnect() {
    if (peer_) {
        enet_peer_disconnect_now(peer_, 0);
        peer_ = nullptr;
    }
    if (host_) {
        enet_host_destroy(host_);
        host_ = nullptr;
    }
    state_ = ConnectionState::Disconnected;
    player_id_ = 0;
    server_cheats_enabled_ = false;
    match_list_.clear();
    lobby_state_.reset();
    latest_snapshot_.reset();
    leaderboards_.reset();
    match_result_.reset();
    snapshot_counter_ = 0;
    combat_events_.clear();
}

void NetworkClient::send_packet(const std::vector<std::uint8_t>& bytes, bool reliable) {
    if (!peer_ || bytes.empty()) {
        return;
    }
    const enet_uint32 flags = reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNSEQUENCED;
    const enet_uint8 channel = reliable ? net::kChannelReliable : net::kChannelUnreliable;
    ENetPacket* pkt = enet_packet_create(bytes.data(), bytes.size(), flags);
    if (pkt && enet_peer_send(peer_, channel, pkt) < 0) {
        enet_packet_destroy(pkt);
    }
}

void NetworkClient::request_match_list() {
    if (!is_connected()) return;
    send_packet(net::encode_list_matches_req(), true);
}

void NetworkClient::request_leaderboards() {
    if (!is_connected()) return;
    send_packet(net::encode_leaderboards_req(), true);
}

void NetworkClient::create_match(net::GameMode mode, std::string_view map_id, std::uint32_t seed,
                                 std::string_view soldier_id, net::Difficulty difficulty) {
    if (!is_connected()) return;
    send_packet(net::encode_create_match_req(
                    {mode, std::string(map_id), seed, std::string(soldier_id), difficulty}),
                true);
}

void NetworkClient::join_match(std::uint32_t match_id, std::string_view soldier_id) {
    if (!is_connected()) return;
    send_packet(net::encode_join_match_req({match_id, std::string(soldier_id)}), true);
}

void NetworkClient::leave_match() {
    if (!is_connected()) return;
    send_packet(net::encode_leave_match_req(), true);
    lobby_state_.reset();
    latest_snapshot_.reset();
    match_result_.reset();
    snapshot_counter_ = 0;
    combat_events_.clear();
}

void NetworkClient::update_lobby(std::string_view soldier_id, bool ready, bool request_start) {
    if (!is_connected()) return;
    send_packet(net::encode_lobby_update_req({std::string(soldier_id), ready, request_start}), true);
}

void NetworkClient::add_bot(std::string_view soldier_id) {
    if (!is_connected()) return;
    send_packet(net::encode_lobby_bot_req({true, std::string(soldier_id), 0}), true);
}

void NetworkClient::remove_bot(std::uint32_t bot_player_id) {
    if (!is_connected()) return;
    send_packet(net::encode_lobby_bot_req({false, "", bot_player_id}), true);
}

void NetworkClient::set_paused(bool paused) {
    if (!is_connected()) return;
    send_packet(net::encode_pause_req({paused}), true);
}

void NetworkClient::send_input(const net::ClientInputMsg& input) {
    if (!is_connected()) return;
    send_packet(net::encode_client_input(input), false);
}

void NetworkClient::send_cheat(const net::CheatCmdReq& cmd) {
    if (!is_connected()) return;
    send_packet(net::encode_cheat_cmd_req(cmd), true);
}

std::vector<net::CombatEventMsg> NetworkClient::drain_combat_events() {
    std::vector<net::CombatEventMsg> out;
    out.swap(combat_events_);
    return out;
}

void NetworkClient::handle_packet(const std::uint8_t* data, std::size_t size) {
    const auto msg_type = net::peek_message_type(data, size);
    if (!msg_type) {
        return;
    }

    switch (*msg_type) {
        case net::MsgType::HelloAck: {
            if (const auto ack = net::decode_hello_ack(data, size)) {
                if (ack->accepted) {
                    player_id_ = ack->player_id;
                    server_cheats_enabled_ = ack->cheats_enabled;
                    state_ = ConnectionState::Connected;
                    request_match_list();
                } else {
                    last_error_ = ack->reject_reason.empty() ? "Server rejected handshake." : ack->reject_reason;
                    disconnect();
                }
            }
            break;
        }
        case net::MsgType::MatchListMsg: {
            if (auto list = net::decode_match_list(data, size)) {
                match_list_ = std::move(list->matches);
            }
            break;
        }
        case net::MsgType::LobbyStateMsg: {
            if (auto lobby = net::decode_lobby_state(data, size)) {
                const bool changed_match = !lobby_state_ || lobby_state_->match_id != lobby->match_id;
                lobby_state_ = std::move(*lobby);
                if (changed_match) {
                    latest_snapshot_.reset();
                    match_result_.reset();
                    snapshot_counter_ = 0;
                    combat_events_.clear();
                }
            }
            break;
        }
        case net::MsgType::ErrorMsg: {
            if (auto err = net::decode_error(data, size)) {
                last_error_ = std::move(err->message);
            }
            break;
        }
        case net::MsgType::WorldSnapshotMsg: {
            if (auto snap = net::decode_world_snapshot(data, size)) {
                if (!lobby_state_ || !lobby_state_->started || snap->match_id != lobby_state_->match_id) {
                    break;
                }
                if (!latest_snapshot_ || snap->server_tick >= latest_snapshot_->server_tick) {
                    latest_snapshot_ = std::move(*snap);
                    ++snapshot_counter_;
                }
            }
            break;
        }
        case net::MsgType::CombatEventMsg: {
            if (auto ev = net::decode_combat_event(data, size)) {
                constexpr std::size_t kMaxQueuedCombatEvents = 512;
                if (combat_events_.size() >= kMaxQueuedCombatEvents) {
                    combat_events_.erase(combat_events_.begin());
                }
                combat_events_.push_back(*ev);
            }
            break;
        }
        case net::MsgType::LeaderboardsMsg: {
            if (auto lb = net::decode_leaderboards(data, size)) {
                leaderboards_ = std::move(*lb);
            }
            break;
        }
        case net::MsgType::MatchResultMsg: {
            if (auto res = net::decode_match_result(data, size)) {
                match_result_ = std::move(*res);
            }
            break;
        }
        default:
            break;
    }
}

void NetworkClient::poll() {
    if (!host_) {
        return;
    }

    ENetEvent event{};
    while (host_ && enet_host_service(host_, &event, 0) > 0) {
        switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT:
                state_ = ConnectionState::Handshaking;
                send_packet(net::encode_hello_req({net::kProtocolVersion, manifest_hash_, player_name_}), true);
                break;

            case ENET_EVENT_TYPE_RECEIVE:
                handle_packet(event.packet->data, event.packet->dataLength);
                enet_packet_destroy(event.packet);
                if (!host_) {
                    return; // handle_packet() disconnected (e.g. rejected HelloAck)
                }
                break;

            case ENET_EVENT_TYPE_DISCONNECT:
                if (last_error_.empty()) {
                    last_error_ = "Disconnected from server.";
                }
                peer_ = nullptr;
                disconnect();
                return;

            default:
                break;
        }
    }
    if (host_) {
        enet_host_flush(host_);
    }
}

} // namespace undying::client
