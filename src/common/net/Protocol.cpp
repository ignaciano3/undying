#include "net/Protocol.hpp"

#include <bit>
#include <cmath>
#include <cstring>

namespace undying::net {

namespace {

bool consume_header(ByteReader& r, MsgType expected) noexcept {
    std::uint8_t raw_type = 0;
    return r.read_u8(raw_type) && static_cast<MsgType>(raw_type) == expected;
}

template <typename EnumT>
bool read_enum(ByteReader& r, EnumT& out, EnumT max_valid) noexcept {
    std::uint8_t raw = 0;
    if (!r.read_u8(raw) || raw > static_cast<std::uint8_t>(max_valid)) {
        return false;
    }
    out = static_cast<EnumT>(raw);
    return true;
}

bool read_difficulty(ByteReader& r, Difficulty& out) noexcept {
    std::uint8_t raw = 0;
    if (!r.read_u8(raw)) {
        return false;
    }
    out = raw <= static_cast<std::uint8_t>(Difficulty::Nightmare) ? static_cast<Difficulty>(raw)
                                                                  : Difficulty::Normal;
    return true;
}

} // namespace

void ByteWriter::write_u8(std::uint8_t v) {
    buf_.push_back(v);
}

void ByteWriter::write_u16(std::uint16_t v) {
    buf_.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    buf_.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
}

void ByteWriter::write_i16(std::int16_t v) {
    write_u16(static_cast<std::uint16_t>(v));
}

void ByteWriter::write_u32(std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) {
        buf_.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
    }
}

void ByteWriter::write_u64(std::uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) {
        buf_.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
    }
}

void ByteWriter::write_f32(float v) {
    write_u32(std::bit_cast<std::uint32_t>(v));
}

void ByteWriter::write_bool(bool v) {
    write_u8(v ? 1U : 0U);
}

void ByteWriter::write_string(std::string_view s) {
    const std::size_t len = std::min<std::size_t>(s.size(), 65535);
    write_u16(static_cast<std::uint16_t>(len));
    buf_.insert(buf_.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(len));
}

bool ByteReader::read_u8(std::uint8_t& out) noexcept {
    if (remaining() < 1) return false;
    out = data_[offset_++];
    return true;
}

bool ByteReader::read_u16(std::uint16_t& out) noexcept {
    if (remaining() < 2) return false;
    out = static_cast<std::uint16_t>(data_[offset_]) |
          (static_cast<std::uint16_t>(data_[offset_ + 1]) << 8U);
    offset_ += 2;
    return true;
}

bool ByteReader::read_i16(std::int16_t& out) noexcept {
    std::uint16_t u = 0;
    if (!read_u16(u)) return false;
    out = static_cast<std::int16_t>(u);
    return true;
}

bool ByteReader::read_u32(std::uint32_t& out) noexcept {
    if (remaining() < 4) return false;
    out = 0;
    for (unsigned i = 0; i < 4; ++i) {
        out |= static_cast<std::uint32_t>(data_[offset_ + i]) << (i * 8U);
    }
    offset_ += 4;
    return true;
}

bool ByteReader::read_u64(std::uint64_t& out) noexcept {
    if (remaining() < 8) return false;
    out = 0;
    for (unsigned i = 0; i < 8; ++i) {
        out |= static_cast<std::uint64_t>(data_[offset_ + i]) << (i * 8U);
    }
    offset_ += 8;
    return true;
}

bool ByteReader::read_f32(float& out) noexcept {
    std::uint32_t bits = 0;
    if (!read_u32(bits)) return false;
    out = std::bit_cast<float>(bits);
    return true;
}

bool ByteReader::read_bool(bool& out) noexcept {
    std::uint8_t b = 0;
    if (!read_u8(b)) return false;
    out = (b != 0);
    return true;
}

bool ByteReader::read_string(std::string& out, std::size_t max_len) {
    std::uint16_t len = 0;
    if (!read_u16(len) || len > max_len || remaining() < len) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(data_ + offset_), len);
    offset_ += len;
    return true;
}

std::optional<MsgType> peek_message_type(const std::uint8_t* data, std::size_t size) noexcept {
    if (!data || size < 1) {
        return std::nullopt;
    }
    const auto raw = data[0];
    if (raw < static_cast<std::uint8_t>(MsgType::HelloReq) ||
        raw > static_cast<std::uint8_t>(MsgType::PauseReq)) {
        return std::nullopt;
    }
    return static_cast<MsgType>(raw);
}

std::vector<std::uint8_t> encode_hello_req(const HelloReq& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::HelloReq));
    w.write_u16(msg.protocol_version);
    w.write_u64(msg.manifest_hash);
    w.write_string(msg.player_name);
    return w.take();
}

std::optional<HelloReq> decode_hello_req(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    HelloReq msg;
    if (!consume_header(r, MsgType::HelloReq) || !r.read_u16(msg.protocol_version) ||
        !r.read_u64(msg.manifest_hash) || !r.read_string(msg.player_name, 64)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_hello_ack(const HelloAck& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::HelloAck));
    w.write_bool(msg.accepted);
    w.write_u32(msg.player_id);
    w.write_string(msg.reject_reason);
    w.write_bool(msg.cheats_enabled);
    return w.take();
}

std::optional<HelloAck> decode_hello_ack(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    HelloAck msg;
    if (!consume_header(r, MsgType::HelloAck) || !r.read_bool(msg.accepted) || !r.read_u32(msg.player_id) ||
        !r.read_string(msg.reject_reason, 256) || !r.read_bool(msg.cheats_enabled)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_list_matches_req() {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::ListMatchesReq));
    return w.take();
}

std::vector<std::uint8_t> encode_match_list(const MatchListMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::MatchListMsg));
    w.write_u16(static_cast<std::uint16_t>(msg.matches.size()));
    for (const auto& m : msg.matches) {
        w.write_u32(m.match_id);
        w.write_u8(static_cast<std::uint8_t>(m.mode));
        w.write_string(m.map_id);
        w.write_u8(m.player_count);
        w.write_u8(m.max_players);
        w.write_bool(m.in_progress);
        w.write_u8(static_cast<std::uint8_t>(m.difficulty));
    }
    return w.take();
}

std::optional<MatchListMsg> decode_match_list(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    if (!consume_header(r, MsgType::MatchListMsg)) return std::nullopt;
    std::uint16_t count = 0;
    if (!r.read_u16(count) || count > 256) return std::nullopt;

    MatchListMsg msg;
    msg.matches.reserve(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        MatchSummary m;
        if (!r.read_u32(m.match_id) || !read_enum(r, m.mode, GameMode::Campaign) || !r.read_string(m.map_id, 128) ||
            !r.read_u8(m.player_count) || !r.read_u8(m.max_players) || !r.read_bool(m.in_progress) ||
            !read_difficulty(r, m.difficulty)) {
            return std::nullopt;
        }
        msg.matches.push_back(std::move(m));
    }
    return msg;
}

std::vector<std::uint8_t> encode_create_match_req(const CreateMatchReq& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::CreateMatchReq));
    w.write_u8(static_cast<std::uint8_t>(msg.mode));
    w.write_string(msg.map_id);
    w.write_u32(msg.seed);
    w.write_string(msg.soldier_id);
    w.write_u8(static_cast<std::uint8_t>(msg.difficulty));
    return w.take();
}

std::optional<CreateMatchReq> decode_create_match_req(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    CreateMatchReq msg;
    if (!consume_header(r, MsgType::CreateMatchReq) || !read_enum(r, msg.mode, GameMode::Campaign) ||
        !r.read_string(msg.map_id, 128) || !r.read_u32(msg.seed) || !r.read_string(msg.soldier_id, 64) ||
        !read_difficulty(r, msg.difficulty)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_join_match_req(const JoinMatchReq& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::JoinMatchReq));
    w.write_u32(msg.match_id);
    w.write_string(msg.soldier_id);
    return w.take();
}

std::optional<JoinMatchReq> decode_join_match_req(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    JoinMatchReq msg;
    if (!consume_header(r, MsgType::JoinMatchReq) || !r.read_u32(msg.match_id) ||
        !r.read_string(msg.soldier_id, 64)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_leave_match_req() {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::LeaveMatchReq));
    return w.take();
}

std::vector<std::uint8_t> encode_lobby_update_req(const LobbyUpdateReq& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::LobbyUpdateReq));
    w.write_string(msg.soldier_id);
    w.write_bool(msg.ready);
    w.write_bool(msg.request_start);
    return w.take();
}

std::optional<LobbyUpdateReq> decode_lobby_update_req(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    LobbyUpdateReq msg;
    if (!consume_header(r, MsgType::LobbyUpdateReq) || !r.read_string(msg.soldier_id, 64) ||
        !r.read_bool(msg.ready) || !r.read_bool(msg.request_start)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_lobby_state(const LobbyStateMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::LobbyStateMsg));
    w.write_u32(msg.match_id);
    w.write_u8(static_cast<std::uint8_t>(msg.mode));
    w.write_string(msg.map_id);
    w.write_u32(msg.seed);
    w.write_u32(msg.host_player_id);
    w.write_bool(msg.started);
    w.write_u8(static_cast<std::uint8_t>(msg.players.size()));
    for (const auto& p : msg.players) {
        w.write_u32(p.player_id);
        w.write_string(p.name);
        w.write_string(p.soldier_id);
        w.write_bool(p.ready);
        w.write_bool(p.is_bot);
    }
    w.write_u8(static_cast<std::uint8_t>(msg.difficulty));
    return w.take();
}

std::optional<LobbyStateMsg> decode_lobby_state(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    LobbyStateMsg msg;
    std::uint8_t count = 0;
    if (!consume_header(r, MsgType::LobbyStateMsg) || !r.read_u32(msg.match_id) ||
        !read_enum(r, msg.mode, GameMode::Campaign) || !r.read_string(msg.map_id, 128) || !r.read_u32(msg.seed) ||
        !r.read_u32(msg.host_player_id) || !r.read_bool(msg.started) || !r.read_u8(count) || count > 16) {
        return std::nullopt;
    }
    msg.players.reserve(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        LobbyPlayerInfo p;
        if (!r.read_u32(p.player_id) || !r.read_string(p.name, 64) || !r.read_string(p.soldier_id, 64) ||
            !r.read_bool(p.ready) || !r.read_bool(p.is_bot)) {
            return std::nullopt;
        }
        msg.players.push_back(std::move(p));
    }
    if (!read_difficulty(r, msg.difficulty)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_error(const ErrorMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::ErrorMsg));
    w.write_string(msg.message);
    return w.take();
}

std::optional<ErrorMsg> decode_error(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    ErrorMsg msg;
    if (!consume_header(r, MsgType::ErrorMsg) || !r.read_string(msg.message, 256)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_client_input(const ClientInputMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::ClientInputMsg));
    w.write_u32(msg.input_seq);
    w.write_f32(msg.move_x);
    w.write_f32(msg.move_y);
    w.write_u16(msg.flags);
    w.write_f32(msg.throw_charge);
    return w.take();
}

std::optional<ClientInputMsg> decode_client_input(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    ClientInputMsg msg;
    if (!consume_header(r, MsgType::ClientInputMsg) || !r.read_u32(msg.input_seq) || !r.read_f32(msg.move_x) ||
        !r.read_f32(msg.move_y) || !r.read_u16(msg.flags) || !r.read_f32(msg.throw_charge)) {
        return std::nullopt;
    }
    if (!std::isfinite(msg.move_x) || !std::isfinite(msg.move_y) || !std::isfinite(msg.throw_charge)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_world_snapshot(const WorldSnapshotMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::WorldSnapshotMsg));
    w.write_u32(msg.match_id);
    w.write_u32(msg.server_tick);
    w.write_u32(msg.last_input_seq);
    w.write_f32(msg.elapsed_sec);
    w.write_u32(msg.kills);
    w.write_u32(msg.bullets_fired);
    w.write_u8(static_cast<std::uint8_t>(msg.director_phase));
    w.write_u16(msg.wave_number);
    w.write_u16(msg.remaining_enemies);
    w.write_f32(msg.campaign_progress);
    w.write_f32(msg.extraction_timer);
    w.write_f32(msg.extraction_x);
    const std::uint8_t match_bits =
        (msg.match_over ? 1U : 0U) | (msg.victory ? 2U : 0U) | (msg.extraction_active ? 4U : 0U);
    w.write_u8(match_bits);
    w.write_bool(msg.paused);
    w.write_u32(msg.paused_by_player_id);

    w.write_u16(static_cast<std::uint16_t>(msg.entities.size()));
    for (const auto& e : msg.entities) {
        w.write_u32(e.entity_id);
        w.write_u32(e.owner_player_id);
        w.write_u8(static_cast<std::uint8_t>(e.kind));
        w.write_u16(e.content_id);
        w.write_f32(e.pos.x);
        w.write_f32(e.pos.y);
        w.write_f32(e.pos.z);
        w.write_f32(e.vel_x);
        w.write_u8(static_cast<std::uint8_t>(e.anim_state));
        const std::uint8_t bits =
            (e.facing_right ? 1U : 0U) | (e.downed ? 2U : 0U) | (e.alive ? 4U : 0U) |
            (e.using_sidearm ? 8U : 0U) | (e.pinned ? 16U : 0U) | (e.smoke_stunned ? 32U : 0U) |
            (e.selected_smoke ? 64U : 0U);
        w.write_u8(bits);
        w.write_f32(e.health);
        w.write_f32(e.max_health);
        w.write_f32(e.temp_health);
        w.write_i16(e.mag_ammo);
        w.write_i16(e.reserve_ammo);
        w.write_f32(e.hit_flash);
        w.write_u8(static_cast<std::uint8_t>(e.consumable));
        w.write_u8(e.downs_count);
        w.write_u8(e.frag_grenades);
        w.write_u8(e.smoke_grenades);
        w.write_f32(e.bleedout_timer);
        w.write_f32(e.revive_progress);
        w.write_f32(e.skill_cooldown);
        w.write_f32(e.shove_cooldown);
    }

    w.write_u16(static_cast<std::uint16_t>(msg.projectiles.size()));
    for (const auto& p : msg.projectiles) {
        w.write_u32(p.proj_id);
        w.write_u8(static_cast<std::uint8_t>(p.kind));
        w.write_f32(p.pos.x);
        w.write_f32(p.pos.y);
        w.write_f32(p.pos.z);
    }

    w.write_u16(static_cast<std::uint16_t>(msg.hazards.size()));
    for (const auto& h : msg.hazards) {
        w.write_u32(h.zone_id);
        w.write_u8(static_cast<std::uint8_t>(h.kind));
        w.write_f32(h.x);
        w.write_f32(h.y);
        w.write_f32(h.radius_x);
        w.write_f32(h.radius_y);
        w.write_f32(h.remaining_sec);
    }

    w.write_u16(static_cast<std::uint16_t>(msg.pickups.size()));
    for (const auto& pk : msg.pickups) {
        w.write_u32(pk.pickup_id);
        w.write_u8(static_cast<std::uint8_t>(pk.kind));
        w.write_f32(pk.x);
        w.write_f32(pk.y);
    }
    return w.take();
}

std::optional<WorldSnapshotMsg> decode_world_snapshot(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    WorldSnapshotMsg msg;
    std::uint8_t match_bits = 0;
    std::uint16_t ent_count = 0;
    if (!consume_header(r, MsgType::WorldSnapshotMsg) || !r.read_u32(msg.match_id) ||
        !r.read_u32(msg.server_tick) ||
        !r.read_u32(msg.last_input_seq) || !r.read_f32(msg.elapsed_sec) || !r.read_u32(msg.kills) ||
        !r.read_u32(msg.bullets_fired) || !read_enum(r, msg.director_phase, DirectorPhase::Relax) ||
        !r.read_u16(msg.wave_number) || !r.read_u16(msg.remaining_enemies) || !r.read_f32(msg.campaign_progress) ||
        !r.read_f32(msg.extraction_timer) || !r.read_f32(msg.extraction_x) || !r.read_u8(match_bits) ||
        !r.read_bool(msg.paused) || !r.read_u32(msg.paused_by_player_id) ||
        !r.read_u16(ent_count) || ent_count > 1024) {
        return std::nullopt;
    }
    msg.match_over = (match_bits & 1U) != 0;
    msg.victory = (match_bits & 2U) != 0;
    msg.extraction_active = (match_bits & 4U) != 0;

    msg.entities.reserve(ent_count);
    for (std::uint16_t i = 0; i < ent_count; ++i) {
        NetEntityState e;
        std::uint8_t bits = 0;
        if (!r.read_u32(e.entity_id) || !r.read_u32(e.owner_player_id) ||
            !read_enum(r, e.kind, NetEntityKind::Enemy) || !r.read_u16(e.content_id) || !r.read_f32(e.pos.x) ||
            !r.read_f32(e.pos.y) || !r.read_f32(e.pos.z) || !r.read_f32(e.vel_x) ||
            !read_enum(r, e.anim_state, NetAnimState::Spray) || !r.read_u8(bits) || !r.read_f32(e.health) ||
            !r.read_f32(e.max_health) || !r.read_f32(e.temp_health) || !r.read_i16(e.mag_ammo) ||
            !r.read_i16(e.reserve_ammo) || !r.read_f32(e.hit_flash) ||
            !read_enum(r, e.consumable, NetConsumableKind::PainPills) || !r.read_u8(e.downs_count) ||
            !r.read_u8(e.frag_grenades) || !r.read_u8(e.smoke_grenades) || !r.read_f32(e.bleedout_timer) ||
            !r.read_f32(e.revive_progress) || !r.read_f32(e.skill_cooldown) || !r.read_f32(e.shove_cooldown)) {
            return std::nullopt;
        }
        e.facing_right = (bits & 1U) != 0;
        e.downed = (bits & 2U) != 0;
        e.alive = (bits & 4U) != 0;
        e.using_sidearm = (bits & 8U) != 0;
        e.pinned = (bits & 16U) != 0;
        e.smoke_stunned = (bits & 32U) != 0;
        e.selected_smoke = (bits & 64U) != 0;
        msg.entities.push_back(e);
    }

    std::uint16_t proj_count = 0;
    if (!r.read_u16(proj_count) || proj_count > 512) {
        return std::nullopt;
    }
    msg.projectiles.reserve(proj_count);
    for (std::uint16_t i = 0; i < proj_count; ++i) {
        NetProjectileState p;
        if (!r.read_u32(p.proj_id) || !read_enum(r, p.kind, NetProjectileKind::VenomBall) || !r.read_f32(p.pos.x) ||
            !r.read_f32(p.pos.y) || !r.read_f32(p.pos.z)) {
            return std::nullopt;
        }
        msg.projectiles.push_back(p);
    }

    std::uint16_t haz_count = 0;
    if (!r.read_u16(haz_count) || haz_count > 256) {
        return std::nullopt;
    }
    msg.hazards.reserve(haz_count);
    for (std::uint16_t i = 0; i < haz_count; ++i) {
        NetHazardZone h;
        if (!r.read_u32(h.zone_id) || !read_enum(r, h.kind, NetHazardKind::AcidPuddle) || !r.read_f32(h.x) ||
            !r.read_f32(h.y) || !r.read_f32(h.radius_x) || !r.read_f32(h.radius_y) || !r.read_f32(h.remaining_sec)) {
            return std::nullopt;
        }
        msg.hazards.push_back(h);
    }

    std::uint16_t pk_count = 0;
    if (!r.read_u16(pk_count) || pk_count > 256) {
        return std::nullopt;
    }
    msg.pickups.reserve(pk_count);
    for (std::uint16_t i = 0; i < pk_count; ++i) {
        NetPickupState pk;
        if (!r.read_u32(pk.pickup_id) || !read_enum(r, pk.kind, NetPickupKind::GrenadePack) || !r.read_f32(pk.x) ||
            !r.read_f32(pk.y)) {
            return std::nullopt;
        }
        msg.pickups.push_back(pk);
    }
    return msg;
}

std::vector<std::uint8_t> encode_combat_event(const CombatEventMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::CombatEventMsg));
    w.write_u8(static_cast<std::uint8_t>(msg.kind));
    w.write_f32(msg.pos.x);
    w.write_f32(msg.pos.y);
    w.write_f32(msg.pos.z);
    w.write_f32(msg.target_x);
    w.write_f32(msg.radius);
    w.write_u8(msg.flags);
    return w.take();
}

std::optional<CombatEventMsg> decode_combat_event(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    CombatEventMsg msg;
    if (!consume_header(r, MsgType::CombatEventMsg) || !read_enum(r, msg.kind, CombatEventKind::ExtractionStarted) ||
        !r.read_f32(msg.pos.x) || !r.read_f32(msg.pos.y) || !r.read_f32(msg.pos.z) || !r.read_f32(msg.target_x) ||
        !r.read_f32(msg.radius) || !r.read_u8(msg.flags)) {
        return std::nullopt;
    }
    return msg;
}

namespace {

void write_lb_list(ByteWriter& w, const std::vector<LeaderboardEntry>& list) {
    w.write_u16(static_cast<std::uint16_t>(list.size()));
    for (const auto& e : list) {
        w.write_string(e.squad_names);
        w.write_u8(static_cast<std::uint8_t>(e.mode));
        w.write_bool(e.victory);
        w.write_f32(e.elapsed_sec);
        w.write_u32(e.kills);
        w.write_u32(e.bullets_fired);
        w.write_u32(e.seed);
    }
}

bool read_lb_list(ByteReader& r, std::vector<LeaderboardEntry>& out) {
    std::uint16_t count = 0;
    if (!r.read_u16(count) || count > 100) return false;
    out.clear();
    out.reserve(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        LeaderboardEntry e;
        if (!r.read_string(e.squad_names, 160) || !read_enum(r, e.mode, GameMode::Campaign) || !r.read_bool(e.victory) ||
            !r.read_f32(e.elapsed_sec) || !r.read_u32(e.kills) || !r.read_u32(e.bullets_fired) ||
            !r.read_u32(e.seed)) {
            return false;
        }
        out.push_back(std::move(e));
    }
    return true;
}

void write_mode_lb(ByteWriter& w, const ModeLeaderboards& lb) {
    write_lb_list(w, lb.top_time);
    write_lb_list(w, lb.top_kills);
    write_lb_list(w, lb.top_bullets);
}

bool read_mode_lb(ByteReader& r, ModeLeaderboards& out) {
    return read_lb_list(r, out.top_time) && read_lb_list(r, out.top_kills) && read_lb_list(r, out.top_bullets);
}

void write_all_lb(ByteWriter& w, const LeaderboardsMsg& msg) {
    write_mode_lb(w, msg.survival);
    write_mode_lb(w, msg.clear_the_zone);
    write_mode_lb(w, msg.campaign);
}

bool read_all_lb(ByteReader& r, LeaderboardsMsg& out) {
    return read_mode_lb(r, out.survival) && read_mode_lb(r, out.clear_the_zone) && read_mode_lb(r, out.campaign);
}

} // namespace

std::vector<std::uint8_t> encode_leaderboards_req() {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::LeaderboardsReq));
    return w.take();
}

std::vector<std::uint8_t> encode_leaderboards(const LeaderboardsMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::LeaderboardsMsg));
    write_all_lb(w, msg);
    return w.take();
}

std::optional<LeaderboardsMsg> decode_leaderboards(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    LeaderboardsMsg msg;
    if (!consume_header(r, MsgType::LeaderboardsMsg) || !read_all_lb(r, msg)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_match_result(const MatchResultMsg& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::MatchResultMsg));
    w.write_u8(static_cast<std::uint8_t>(msg.mode));
    w.write_bool(msg.victory);
    w.write_f32(msg.elapsed_sec);
    w.write_u32(msg.kills);
    w.write_u32(msg.bullets_fired);
    w.write_u32(msg.rank_time);
    w.write_u32(msg.rank_kills);
    w.write_u32(msg.rank_bullets);
    write_all_lb(w, msg.leaderboards);
    return w.take();
}

std::optional<MatchResultMsg> decode_match_result(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    MatchResultMsg msg;
    if (!consume_header(r, MsgType::MatchResultMsg) || !read_enum(r, msg.mode, GameMode::Campaign) ||
        !r.read_bool(msg.victory) || !r.read_f32(msg.elapsed_sec) || !r.read_u32(msg.kills) ||
        !r.read_u32(msg.bullets_fired) || !r.read_u32(msg.rank_time) || !r.read_u32(msg.rank_kills) ||
        !r.read_u32(msg.rank_bullets) || !read_all_lb(r, msg.leaderboards)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_cheat_cmd_req(const CheatCmdReq& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::CheatCmdReq));
    w.write_u8(static_cast<std::uint8_t>(msg.action));
    w.write_string(msg.target_id);
    w.write_u32(msg.param);
    return w.take();
}

std::optional<CheatCmdReq> decode_cheat_cmd_req(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    CheatCmdReq msg;
    if (!consume_header(r, MsgType::CheatCmdReq) || !read_enum(r, msg.action, CheatAction::TriggerExtraction) ||
        !r.read_string(msg.target_id, 64) || !r.read_u32(msg.param)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_lobby_bot_req(const LobbyBotReq& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::LobbyBotReq));
    w.write_bool(msg.add);
    w.write_string(msg.soldier_id);
    w.write_u32(msg.bot_player_id);
    return w.take();
}

std::optional<LobbyBotReq> decode_lobby_bot_req(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    LobbyBotReq msg;
    if (!consume_header(r, MsgType::LobbyBotReq) || !r.read_bool(msg.add) || !r.read_string(msg.soldier_id, 64) ||
        !r.read_u32(msg.bot_player_id)) {
        return std::nullopt;
    }
    return msg;
}

std::vector<std::uint8_t> encode_pause_req(const PauseReq& msg) {
    ByteWriter w;
    w.write_u8(static_cast<std::uint8_t>(MsgType::PauseReq));
    w.write_bool(msg.paused);
    return w.take();
}

std::optional<PauseReq> decode_pause_req(const std::uint8_t* data, std::size_t size) {
    ByteReader r(data, size);
    PauseReq msg;
    if (!consume_header(r, MsgType::PauseReq) || !r.read_bool(msg.paused)) {
        return std::nullopt;
    }
    return msg;
}

} // namespace undying::net
