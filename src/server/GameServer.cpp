#include "GameServer.hpp"

#include <chrono>
#include <iostream>
#include <random>
#include <thread>

namespace undying::server {

GameServer::GameServer(const ContentRegistry& registry, std::filesystem::path persistence_dir_override)
    : registry_(registry),
      leaderboards_((persistence_dir_override.empty()
                         ? std::filesystem::path(registry.server_config().persistence_dir)
                         : std::move(persistence_dir_override)) /
                    "survival_leaderboard.yaml") {}

GameServer::~GameServer() {
    stop();
}

bool GameServer::start(std::uint16_t port_override, bool initialize_enet) {
    stop();
    if (initialize_enet) {
        if (enet_initialize() != 0) {
            std::cerr << "[GameServer] enet_initialize failed.\n";
            return false;
        }
        enet_initialized_ = true;
    }

    const auto& cfg = registry_.server_config();
    ENetAddress address{};
    address.host = ENET_HOST_ANY;
    address.port = port_override != 0 ? port_override : cfg.port;

    host_ = enet_host_create(&address, static_cast<std::size_t>(cfg.max_clients), 2, 0, 0);
    if (!host_) {
        std::cerr << "[GameServer] Failed to bind UDP port " << address.port << ".\n";
        stop();
        return false;
    }
    bound_port_ = host_->address.port;
    leaderboards_.load();
    return true;
}

void GameServer::stop() {
    matches_.clear();
    sessions_.clear();
    if (host_) {
        enet_host_destroy(host_);
        host_ = nullptr;
    }
    if (enet_initialized_) {
        enet_deinitialize();
        enet_initialized_ = false;
    }
    bound_port_ = 0;
}

void GameServer::send_packet(ENetPeer* peer, const std::vector<std::uint8_t>& bytes, bool reliable) {
    if (!peer || bytes.empty()) {
        return;
    }
    const enet_uint32 flags = reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNSEQUENCED;
    const enet_uint8 channel = reliable ? net::kChannelReliable : net::kChannelUnreliable;
    ENetPacket* pkt = enet_packet_create(bytes.data(), bytes.size(), flags);
    if (pkt && enet_peer_send(peer, channel, pkt) < 0) {
        enet_packet_destroy(pkt);
    }
}

void GameServer::send_error(ENetPeer* peer, const std::string& msg) {
    send_packet(peer, net::encode_error({msg}), true);
}

GameServer::ClientSession* GameServer::find_session(ENetPeer* peer) {
    auto it = sessions_.find(peer);
    return it == sessions_.end() ? nullptr : &it->second;
}

GameServer::ClientSession* GameServer::find_session_by_player(std::uint32_t player_id) {
    for (auto& [_, sess] : sessions_) {
        if (sess.player_id == player_id) {
            return &sess;
        }
    }
    return nullptr;
}

MatchRoom* GameServer::find_match(std::uint32_t match_id) {
    auto it = matches_.find(match_id);
    return it == matches_.end() ? nullptr : it->second.get();
}

void GameServer::broadcast_lobby_state(const MatchRoom& room) {
    const auto bytes = net::encode_lobby_state(room.build_lobby_state());
    for (std::uint32_t pid : room.player_ids()) {
        if (auto* sess = find_session_by_player(pid)) {
            send_packet(sess->peer, bytes, true);
        }
    }
}

void GameServer::broadcast_snapshots_and_events(MatchRoom& room, bool send_snapshots) {
    const auto events = room.drain_combat_events();
    const auto pids = room.player_ids();

    for (const auto& ev : events) {
        const auto bytes = net::encode_combat_event(ev);
        for (std::uint32_t pid : pids) {
            if (auto* sess = find_session_by_player(pid)) {
                send_packet(sess->peer, bytes, true);
            }
        }
    }

    if (send_snapshots) {
        for (std::uint32_t pid : pids) {
            if (auto* sess = find_session_by_player(pid)) {
                const auto snap_bytes = net::encode_world_snapshot(room.build_snapshot_for(pid));
                send_packet(sess->peer, snap_bytes, false);
            }
        }
    }

    dispatch_match_result_if_needed(room);
}

void GameServer::dispatch_match_result_if_needed(MatchRoom& room) {
    if (!room.match_over() || room.result_dispatched()) {
        return;
    }
    room.mark_result_dispatched();

    net::MatchResultMsg res{};
    res.mode = room.mode();
    res.victory = room.victory();
    res.elapsed_sec = room.elapsed_sec();
    res.kills = room.kills();
    res.bullets_fired = room.bullets_fired();

    SurvivalRanks ranks{0, 0, 0};
    if (!room.cheats_used()) {
        const net::LeaderboardEntry entry{
            room.squad_names_csv(), room.mode(),         room.victory(),
            room.elapsed_sec(),     room.kills(),        room.bullets_fired(),
            room.seed(),
        };
        ranks = leaderboards_.record_run(entry);
    }
    res.rank_time = ranks.rank_time;
    res.rank_kills = ranks.rank_kills;
    res.rank_bullets = ranks.rank_bullets;
    res.leaderboards = leaderboards_.build_leaderboards(5);

    std::cout << "[GameServer] Match #" << room.match_id() << " finished (" << room.squad_names_csv() << " ["
              << net::game_mode_name(room.mode()) << "], " << (room.victory() ? "VICTORY" : "DEFEAT")
              << ", time=" << room.elapsed_sec() << "s, kills=" << room.kills()
              << ", bullets=" << room.bullets_fired() << ") -> ";
    if (room.cheats_used()) {
        std::cout << "unranked (cheats enabled).\n";
    } else if (ranks.rank_time > 0) {
        std::cout << "ranks #" << ranks.rank_time << "/#" << ranks.rank_kills << "/#" << ranks.rank_bullets << ".\n";
    } else {
        std::cout << "unranked (defeat).\n";
    }

    const auto bytes = net::encode_match_result(res);
    for (std::uint32_t pid : room.player_ids()) {
        if (auto* sess = find_session_by_player(pid)) {
            send_packet(sess->peer, bytes, true);
        }
    }
}

void GameServer::remove_player_from_match(std::uint32_t match_id, std::uint32_t player_id) {
    if (match_id == 0) {
        return;
    }
    if (auto mit = matches_.find(match_id); mit != matches_.end()) {
        mit->second->remove_player(player_id);
        if (mit->second->empty()) {
            std::cout << "[GameServer] Closing empty match #" << match_id << ".\n";
            matches_.erase(mit);
        } else {
            broadcast_lobby_state(*mit->second);
        }
    }
}

void GameServer::handle_disconnect(ENetPeer* peer) {
    auto it = sessions_.find(peer);
    if (it == sessions_.end()) {
        return;
    }
    const std::uint32_t pid = it->second.player_id;
    const std::uint32_t mid = it->second.match_id;
    std::cout << "[GameServer] Player " << pid << " (" << it->second.name << ") disconnected.\n";
    sessions_.erase(it);
    remove_player_from_match(mid, pid);
}

void GameServer::on_hello_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size) {
    const auto req = net::decode_hello_req(data, size);
    if (!req) {
        send_error(peer, "Invalid HelloReq.");
        return;
    }
    net::HelloAck ack{};
    if (req->protocol_version != net::kProtocolVersion) {
        ack.accepted = false;
        ack.reject_reason = "Protocol version mismatch.";
    } else if (req->manifest_hash != registry_.manifest_hash()) {
        ack.accepted = false;
        ack.reject_reason = "Content manifest mismatch between client and server config.";
    } else {
        sess.handshake_ok = true;
        sess.name = req->player_name.empty() ? ("Survivor_" + std::to_string(sess.player_id)) : req->player_name;
        ack.accepted = true;
        ack.player_id = sess.player_id;
        ack.cheats_enabled = registry_.server_config().enable_cheats;
        std::cout << "[GameServer] Player #" << sess.player_id << " (" << sess.name << ") authenticated.\n";
    }
    send_packet(peer, net::encode_hello_ack(ack), true);
}

void GameServer::on_list_matches_req(ENetPeer* peer) {
    net::MatchListMsg list;
    for (const auto& [_, room] : matches_) {
        list.matches.push_back(room->build_summary());
    }
    send_packet(peer, net::encode_match_list(list), true);
}

void GameServer::on_create_match_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data,
                                     std::size_t size) {
    const auto req = net::decode_create_match_req(data, size);
    if (!req) {
        send_error(peer, "Invalid CreateMatchReq.");
        return;
    }
    if (static_cast<int>(matches_.size()) >= registry_.server_config().max_matches) {
        send_error(peer, "Server match limit reached.");
        return;
    }

    const MapDef* map = registry_.find_map(req->map_id);
    if (!map && !registry_.maps().empty()) {
        map = &registry_.maps().front();
    }
    if (!map) {
        send_error(peer, "No maps configured on server.");
        return;
    }

    // Leave any prior match first
    if (sess.match_id != 0) {
        const std::uint32_t old_mid = sess.match_id;
        sess.match_id = 0;
        remove_player_from_match(old_mid, sess.player_id);
    }

    std::uint32_t seed = req->seed;
    if (seed == 0) {
        std::random_device rd;
        seed = rd();
    }

    const std::uint32_t mid = next_match_id_++;
    auto room = std::make_unique<MatchRoom>(mid, req->mode, *map, seed, registry_, req->difficulty);
    std::string err;
    if (!room->add_player(sess.player_id, sess.name, req->soldier_id, err)) {
        send_error(peer, err);
        return;
    }

    sess.match_id = mid;
    std::cout << "[GameServer] Created match #" << mid << " (" << net::game_mode_name(req->mode) << " on " << map->id
              << ") by " << sess.name << ".\n";
    broadcast_lobby_state(*room);
    matches_.emplace(mid, std::move(room));
}

void GameServer::on_join_match_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size) {
    const auto req = net::decode_join_match_req(data, size);
    if (!req) {
        send_error(peer, "Invalid JoinMatchReq.");
        return;
    }
    if (sess.match_id == req->match_id) {
        if (MatchRoom* room = find_match(req->match_id)) {
            broadcast_lobby_state(*room);
        }
        return;
    }
    MatchRoom* room = find_match(req->match_id);
    if (!room) {
        send_error(peer, "Match #" + std::to_string(req->match_id) + " not found.");
        return;
    }
    std::string err;
    if (!room->add_player(sess.player_id, sess.name, req->soldier_id, err)) {
        send_error(peer, err);
        return;
    }
    const std::uint32_t old_mid = sess.match_id;
    sess.match_id = req->match_id;
    if (old_mid != 0 && old_mid != req->match_id) {
        remove_player_from_match(old_mid, sess.player_id);
    }
    std::cout << "[GameServer] Player " << sess.name << " joined match #" << req->match_id << ".\n";
    if (MatchRoom* joined = find_match(req->match_id)) {
        broadcast_lobby_state(*joined);
    }
}

void GameServer::on_leave_match_req(ClientSession& sess) {
    if (sess.match_id == 0) {
        return;
    }
    const std::uint32_t mid = sess.match_id;
    sess.match_id = 0;
    remove_player_from_match(mid, sess.player_id);
}

void GameServer::on_lobby_update_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data,
                                     std::size_t size) {
    const auto req = net::decode_lobby_update_req(data, size);
    MatchRoom* room = (req && sess.match_id != 0) ? find_match(sess.match_id) : nullptr;
    if (!room) {
        return;
    }
    std::string err;
    if (!room->update_player(sess.player_id, *req, err)) {
        send_error(peer, err);
        return;
    }
    broadcast_lobby_state(*room);
    if (room->started()) {
        broadcast_snapshots_and_events(*room, true);
    }
}

void GameServer::on_client_input_msg(ClientSession& sess, const std::uint8_t* data, std::size_t size) {
    const auto inp = net::decode_client_input(data, size);
    if (MatchRoom* room = (inp && sess.match_id != 0) ? find_match(sess.match_id) : nullptr) {
        room->submit_input(sess.player_id, *inp);
    }
}

void GameServer::on_cheat_cmd_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size) {
    if (!registry_.server_config().enable_cheats) {
        send_error(peer, "Cheats are disabled on this server.");
        return;
    }
    const auto req = net::decode_cheat_cmd_req(data, size);
    MatchRoom* room = (req && sess.match_id != 0) ? find_match(sess.match_id) : nullptr;
    if (!room) {
        return;
    }
    std::string err;
    if (!room->apply_cheat(sess.player_id, *req, err)) {
        send_error(peer, err);
        return;
    }
    broadcast_snapshots_and_events(*room, true);
}

void GameServer::on_lobby_bot_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size) {
    const auto req = net::decode_lobby_bot_req(data, size);
    MatchRoom* room = (req && sess.match_id != 0) ? find_match(sess.match_id) : nullptr;
    if (!room) {
        return;
    }
    std::string err;
    const bool ok = req->add
        ? room->add_bot(sess.player_id, req->soldier_id, err)
        : room->remove_bot(sess.player_id, req->bot_player_id, err);
    if (!ok) {
        send_error(peer, err);
        return;
    }
    broadcast_lobby_state(*room);
}

void GameServer::on_pause_req(ENetPeer* peer, ClientSession& sess, const std::uint8_t* data, std::size_t size) {
    const auto req = net::decode_pause_req(data, size);
    MatchRoom* room = (req && sess.match_id != 0) ? find_match(sess.match_id) : nullptr;
    if (!room) {
        return;
    }
    std::string err;
    if (!room->set_paused(sess.player_id, req->paused, err)) {
        send_error(peer, err);
        return;
    }
    broadcast_snapshots_and_events(*room, true);
}

void GameServer::handle_packet(ENetPeer* peer, const std::uint8_t* data, std::size_t size) {
    auto* sess = find_session(peer);
    if (!sess) {
        return;
    }

    const auto msg_type = net::peek_message_type(data, size);
    if (!msg_type) {
        send_error(peer, "Malformed packet.");
        return;
    }

    if (*msg_type == net::MsgType::HelloReq) {
        on_hello_req(peer, *sess, data, size);
        return;
    }

    if (!sess->handshake_ok) {
        send_error(peer, "Handshake required before sending messages.");
        return;
    }

    switch (*msg_type) {
        case net::MsgType::ListMatchesReq:
            on_list_matches_req(peer);
            break;
        case net::MsgType::CreateMatchReq:
            on_create_match_req(peer, *sess, data, size);
            break;
        case net::MsgType::JoinMatchReq:
            on_join_match_req(peer, *sess, data, size);
            break;
        case net::MsgType::LeaveMatchReq:
            on_leave_match_req(*sess);
            break;
        case net::MsgType::LobbyUpdateReq:
            on_lobby_update_req(peer, *sess, data, size);
            break;
        case net::MsgType::ClientInputMsg:
            on_client_input_msg(*sess, data, size);
            break;
        case net::MsgType::LeaderboardsReq:
            send_packet(peer, net::encode_leaderboards(leaderboards_.build_leaderboards(10)), true);
            break;
        case net::MsgType::CheatCmdReq:
            on_cheat_cmd_req(peer, *sess, data, size);
            break;
        case net::MsgType::LobbyBotReq:
            on_lobby_bot_req(peer, *sess, data, size);
            break;
        case net::MsgType::PauseReq:
            on_pause_req(peer, *sess, data, size);
            break;
        default:
            break;
    }
}

void GameServer::step(float dt_sec) {
    if (!host_) {
        return;
    }

    ENetEvent event{};
    while (enet_host_service(host_, &event, 0) > 0) {
        switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT: {
                ClientSession sess;
                sess.peer = event.peer;
                sess.player_id = next_player_id_++;
                sessions_[event.peer] = std::move(sess);
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE:
                handle_packet(event.peer, event.packet->data, event.packet->dataLength);
                enet_packet_destroy(event.packet);
                break;
            case ENET_EVENT_TYPE_DISCONNECT:
                handle_disconnect(event.peer);
                break;
            default:
                break;
        }
    }

    const auto& cfg = registry_.server_config();
    const float tick_dt = 1.0f / static_cast<float>(std::max(10, cfg.tick_rate_hz));
    const float snap_dt = 1.0f / static_cast<float>(std::max(5, cfg.snapshot_rate_hz));

    sim_accumulator_ += std::min(dt_sec, 0.1f);
    snapshot_accumulator_ += std::min(dt_sec, 0.1f);

    bool ticked = false;
    while (sim_accumulator_ >= tick_dt) {
        sim_accumulator_ -= tick_dt;
        ticked = true;
        for (auto& [_, room] : matches_) {
            if (room->started()) {
                room->tick(tick_dt);
            }
        }
    }

    const bool send_snap = (snapshot_accumulator_ >= snap_dt);
    if (send_snap) {
        snapshot_accumulator_ = std::fmod(snapshot_accumulator_, snap_dt);
    }

    if (ticked || send_snap) {
        for (auto& [_, room] : matches_) {
            if (room->started()) {
                broadcast_snapshots_and_events(*room, send_snap);
            }
        }
        enet_host_flush(host_);
    }
}

void GameServer::run_loop(std::atomic<bool>& running) {
    using Clock = std::chrono::steady_clock;
    auto prev = Clock::now();
    while (running.load()) {
        const auto now = Clock::now();
        const float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;
        step(dt);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

} // namespace undying::server
