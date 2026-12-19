#pragma once

#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace undying::net {

inline constexpr std::uint16_t kProtocolVersion = 8;
inline constexpr std::uint8_t kChannelReliable = 0;
inline constexpr std::uint8_t kChannelUnreliable = 1;
inline constexpr std::uint32_t kBotPlayerIdBase = 0x40000000u;

constexpr bool is_bot_player_id(std::uint32_t id) noexcept {
    return id >= kBotPlayerIdBase;
}

enum class MsgType : std::uint8_t {
    HelloReq = 1,
    HelloAck = 2,
    ListMatchesReq = 3,
    MatchListMsg = 4,
    CreateMatchReq = 5,
    JoinMatchReq = 6,
    LeaveMatchReq = 7,
    LobbyUpdateReq = 8,
    LobbyStateMsg = 9,
    ErrorMsg = 10,
    ClientInputMsg = 11,
    WorldSnapshotMsg = 12,
    CombatEventMsg = 13,
    LeaderboardsReq = 14,
    LeaderboardsMsg = 15,
    MatchResultMsg = 16,
    CheatCmdReq = 17,
    LobbyBotReq = 18,
    PauseReq = 19,
};

enum class GameMode : std::uint8_t {
    ClearTheZone = 0,
    Survival = 1,
    Campaign = 2,
};

enum class Difficulty : std::uint8_t {
    Easy = 0,
    Normal = 1,
    Hard = 2,
    Nightmare = 3,
};

constexpr std::string_view difficulty_name(Difficulty difficulty) noexcept {
    switch (difficulty) {
        case Difficulty::Easy: return "Easy";
        case Difficulty::Normal: return "Normal";
        case Difficulty::Hard: return "Hard";
        case Difficulty::Nightmare: return "Nightmare";
    }
    return "Normal";
}

constexpr std::string_view game_mode_name(GameMode mode) noexcept {
    switch (mode) {
        case GameMode::ClearTheZone: return "Clear the Zone";
        case GameMode::Survival: return "Survival";
        case GameMode::Campaign: return "Campaign";
    }
    return "Unknown";
}

constexpr std::string_view game_mode_description(GameMode mode) noexcept {
    switch (mode) {
        case GameMode::ClearTheZone:
            return "Push through a fixed infected roster (including a guaranteed Witch) and eliminate every infected in the zone to win.";
        case GameMode::Survival:
            return "Hold out against endless escalating AI Director waves with progressive special infected and periodic supply drops. Survive as long as possible.";
        case GameMode::Campaign:
            return "Fight through a seeded multi-chunk street run from the Safe Room to the Extraction zone and survive the final holdout to escape.";
    }
    return "";
}

enum class DirectorPhase : std::uint8_t {
    BuildUp = 0,
    Peak = 1,
    Relax = 2,
};

constexpr std::string_view director_phase_name(DirectorPhase phase) noexcept {
    switch (phase) {
        case DirectorPhase::BuildUp: return "Build-Up";
        case DirectorPhase::Peak: return "HORDE PEAK";
        case DirectorPhase::Relax: return "Calm Window";
    }
    return "Unknown";
}

enum class NetEntityKind : std::uint8_t {
    Soldier = 0,
    Enemy = 1,
};

enum class NetAnimState : std::uint8_t {
    Idle = 0,
    Walk,
    Run,
    Shoot,
    Reload,
    Melee,
    Grenade,
    Jump,
    Hurt,
    Dead,
    Protect,
    CrouchTelegraph,
    Scream,
    Spray,
};

constexpr std::string_view net_anim_clip(NetAnimState state) noexcept {
    switch (state) {
        case NetAnimState::Idle: return "Idle";
        case NetAnimState::Walk: return "Walk";
        case NetAnimState::Run: return "Run";
        case NetAnimState::Shoot: return "Shot_1";
        case NetAnimState::Reload: return "Recharge";
        case NetAnimState::Melee: return "Attack";
        case NetAnimState::Grenade: return "Grenade";
        case NetAnimState::Jump: return "Jump";
        case NetAnimState::Hurt: return "Hurt";
        case NetAnimState::Dead: return "Dead";
        case NetAnimState::Protect: return "Protect";
        case NetAnimState::CrouchTelegraph: return "Eating";
        case NetAnimState::Scream: return "Attack";
        case NetAnimState::Spray: return "Attack_2";
    }
    return "Idle";
}

enum class NetProjectileKind : std::uint8_t {
    FragGrenade = 0,
    SmokeGrenade = 1,
    AirstrikeBomb = 2,
    VenomBall = 3,
};

constexpr std::string_view net_projectile_id(NetProjectileKind kind) noexcept {
    switch (kind) {
        case NetProjectileKind::FragGrenade: return "frag_grenade";
        case NetProjectileKind::SmokeGrenade: return "smoke_grenade";
        case NetProjectileKind::AirstrikeBomb: return "airstrike_bomb";
        case NetProjectileKind::VenomBall: return "venom_ball";
    }
    return "frag_grenade";
}

enum class NetHazardKind : std::uint8_t {
    SmokeCloud = 0,
    AcidPuddle = 1,
};

enum class NetPickupKind : std::uint8_t {
    AmmoCrate = 0,
    Medkit = 1,
    PainPills = 2,
    GrenadePack = 3,
};

constexpr std::string_view net_pickup_name(NetPickupKind kind) noexcept {
    switch (kind) {
        case NetPickupKind::AmmoCrate: return "Ammo Crate";
        case NetPickupKind::Medkit: return "Medkit";
        case NetPickupKind::PainPills: return "Pain Pills";
        case NetPickupKind::GrenadePack: return "Grenade Pack";
    }
    return "Supply";
}

enum class NetConsumableKind : std::uint8_t {
    None = 0,
    Medkit = 1,
    PainPills = 2,
};

constexpr std::string_view net_consumable_name(NetConsumableKind kind) noexcept {
    switch (kind) {
        case NetConsumableKind::None: return "None";
        case NetConsumableKind::Medkit: return "Medkit";
        case NetConsumableKind::PainPills: return "Pain Pills";
    }
    return "None";
}

enum class CombatEventKind : std::uint8_t {
    Shot = 0,
    Explosion = 1,
    Shove = 2,
    Hit = 3,
    Downed = 4,
    Revived = 5,
    SmokePop = 6,
    WitchScream = 7,
    VenomSpray = 8,
    GuardBlock = 9,
    PinStart = 10,
    PinBreak = 11,
    PickupCollected = 12,
    HealUsed = 13,
    ExtractionStarted = 14,
};

namespace InputFlags {
inline constexpr std::uint16_t kSprint = 1U << 0;
inline constexpr std::uint16_t kShoot = 1U << 1;
inline constexpr std::uint16_t kReload = 1U << 2;
inline constexpr std::uint16_t kShove = 1U << 3;
inline constexpr std::uint16_t kThrowRelease = 1U << 4;
inline constexpr std::uint16_t kSwitchWeapon = 1U << 5;
inline constexpr std::uint16_t kInteract = 1U << 6;
inline constexpr std::uint16_t kHealSelf = 1U << 7;
inline constexpr std::uint16_t kCycleGrenade = 1U << 8;
} // namespace InputFlags

// ---------------------------------------------------------------------------
// Message Payloads
// ---------------------------------------------------------------------------

struct HelloReq {
    std::uint16_t protocol_version = kProtocolVersion;
    std::uint64_t manifest_hash = 0;
    std::string player_name;
};

struct HelloAck {
    bool accepted = false;
    std::uint32_t player_id = 0;
    std::string reject_reason;
    bool cheats_enabled = false;
};

struct MatchSummary {
    std::uint32_t match_id = 0;
    GameMode mode = GameMode::ClearTheZone;
    std::string map_id;
    std::uint8_t player_count = 0;
    std::uint8_t max_players = 4;
    bool in_progress = false;
    Difficulty difficulty = Difficulty::Normal;
};

struct MatchListMsg {
    std::vector<MatchSummary> matches;
};

struct CreateMatchReq {
    GameMode mode = GameMode::ClearTheZone;
    std::string map_id;
    std::uint32_t seed = 0;
    std::string soldier_id;
    Difficulty difficulty = Difficulty::Normal;
};

struct JoinMatchReq {
    std::uint32_t match_id = 0;
    std::string soldier_id;
};

struct LobbyUpdateReq {
    std::string soldier_id;
    bool ready = false;
    bool request_start = false;
};

struct LobbyPlayerInfo {
    std::uint32_t player_id = 0;
    std::string name;
    std::string soldier_id;
    bool ready = false;
    bool is_bot = false;
};

struct LobbyBotReq {
    bool add = true;
    std::string soldier_id;
    std::uint32_t bot_player_id = 0;
};

struct PauseReq {
    bool paused = false;
};

struct LobbyStateMsg {
    std::uint32_t match_id = 0;
    GameMode mode = GameMode::ClearTheZone;
    std::string map_id;
    std::uint32_t seed = 0;
    std::uint32_t host_player_id = 0;
    bool started = false;
    std::vector<LobbyPlayerInfo> players;
    Difficulty difficulty = Difficulty::Normal;
};

struct ErrorMsg {
    std::string message;
};

struct ClientInputMsg {
    std::uint32_t input_seq = 0;
    float move_x = 0.0f;
    float move_y = 0.0f;
    std::uint16_t flags = 0;
    float throw_charge = 0.0f;
};

struct NetEntityState {
    std::uint32_t entity_id = 0;
    std::uint32_t owner_player_id = 0; // 0 for enemies
    NetEntityKind kind = NetEntityKind::Soldier;
    ContentId content_id = 0;
    Vec3 pos{};
    float vel_x = 0.0f;
    bool facing_right = true;
    NetAnimState anim_state = NetAnimState::Idle;
    float health = 100.0f;
    float max_health = 100.0f;
    float temp_health = 0.0f;
    std::int16_t mag_ammo = 0;
    std::int16_t reserve_ammo = 0;
    float hit_flash = 0.0f;
    bool downed = false;
    bool alive = true;
    bool using_sidearm = false;
    bool pinned = false;
    bool smoke_stunned = false;
    bool selected_smoke = false;
    NetConsumableKind consumable = NetConsumableKind::None;
    std::uint8_t downs_count = 0;
    std::uint8_t frag_grenades = 0;
    std::uint8_t smoke_grenades = 0;
    float bleedout_timer = 0.0f;
    float revive_progress = 0.0f;
    float skill_cooldown = 0.0f;
    float shove_cooldown = 0.0f;
};

struct NetProjectileState {
    std::uint32_t proj_id = 0;
    NetProjectileKind kind = NetProjectileKind::FragGrenade;
    Vec3 pos{};
};

struct NetHazardZone {
    std::uint32_t zone_id = 0;
    NetHazardKind kind = NetHazardKind::SmokeCloud;
    float x = 0.0f;
    float y = 0.0f;
    float radius_x = 120.0f;
    float radius_y = 50.0f;
    float remaining_sec = 0.0f;
};

struct NetPickupState {
    std::uint32_t pickup_id = 0;
    NetPickupKind kind = NetPickupKind::AmmoCrate;
    float x = 0.0f;
    float y = 0.0f;
};

struct WorldSnapshotMsg {
    std::uint32_t match_id = 0;
    std::uint32_t server_tick = 0;
    std::uint32_t last_input_seq = 0;
    float elapsed_sec = 0.0f;
    std::uint32_t kills = 0;
    std::uint32_t bullets_fired = 0;
    DirectorPhase director_phase = DirectorPhase::BuildUp;
    std::uint16_t wave_number = 1;
    std::uint16_t remaining_enemies = 0;
    float campaign_progress = 0.0f;
    bool extraction_active = false;
    float extraction_timer = 0.0f;
    float extraction_x = 0.0f;
    bool match_over = false;
    bool victory = false;
    bool paused = false;
    std::uint32_t paused_by_player_id = 0;
    std::vector<NetEntityState> entities;
    std::vector<NetProjectileState> projectiles;
    std::vector<NetHazardZone> hazards;
    std::vector<NetPickupState> pickups;
};

struct LeaderboardEntry {
    std::string squad_names;
    GameMode mode = GameMode::Survival;
    bool victory = false;
    float elapsed_sec = 0.0f;
    std::uint32_t kills = 0;
    std::uint32_t bullets_fired = 0;
    std::uint32_t seed = 0;
};

struct ModeLeaderboards {
    std::vector<LeaderboardEntry> top_time;
    std::vector<LeaderboardEntry> top_kills;
    std::vector<LeaderboardEntry> top_bullets;
};

struct LeaderboardsMsg {
    ModeLeaderboards survival;
    ModeLeaderboards clear_the_zone;
    ModeLeaderboards campaign;

    const ModeLeaderboards& for_mode(GameMode mode) const noexcept {
        switch (mode) {
            case GameMode::ClearTheZone: return clear_the_zone;
            case GameMode::Survival: return survival;
            case GameMode::Campaign: return campaign;
        }
        return survival;
    }

    ModeLeaderboards& for_mode(GameMode mode) noexcept {
        switch (mode) {
            case GameMode::ClearTheZone: return clear_the_zone;
            case GameMode::Survival: return survival;
            case GameMode::Campaign: return campaign;
        }
        return survival;
    }
};

struct MatchResultMsg {
    GameMode mode = GameMode::ClearTheZone;
    bool victory = false;
    float elapsed_sec = 0.0f;
    std::uint32_t kills = 0;
    std::uint32_t bullets_fired = 0;
    std::uint32_t rank_time = 0;    // 1-based rank if run qualified (0 on non-Survival defeat)
    std::uint32_t rank_kills = 0;
    std::uint32_t rank_bullets = 0;
    LeaderboardsMsg leaderboards{};
};

enum class CheatAction : std::uint8_t {
    ToggleGodMode = 0,
    ToggleInfiniteAmmo = 1,
    SetHealthOne = 2,
    HealFull = 3,
    KillAllEnemies = 4,
    SpawnEnemy = 5,
    SpawnPickup = 6,
    TriggerExtraction = 7,
};

struct CheatCmdReq {
    CheatAction action = CheatAction::ToggleGodMode;
    std::string target_id;
    std::uint32_t param = 0;
};

struct CombatEventMsg {
    CombatEventKind kind = CombatEventKind::Shot;
    Vec3 pos{};
    float target_x = 0.0f;
    float radius = 0.0f;
    std::uint8_t flags = 0; // bit 0: piercing / airstrike / smoke variant
};

// ---------------------------------------------------------------------------
// Safe Binary Reader / Writer & Encode / Decode API
// ---------------------------------------------------------------------------

class ByteWriter {
public:
    void write_u8(std::uint8_t v);
    void write_u16(std::uint16_t v);
    void write_i16(std::int16_t v);
    void write_u32(std::uint32_t v);
    void write_u64(std::uint64_t v);
    void write_f32(float v);
    void write_bool(bool v);
    void write_string(std::string_view s);

    const std::vector<std::uint8_t>& bytes() const noexcept { return buf_; }
    std::vector<std::uint8_t> take() noexcept { return std::move(buf_); }

private:
    std::vector<std::uint8_t> buf_;
};

class ByteReader {
public:
    ByteReader(const std::uint8_t* data, std::size_t size) noexcept : data_(data), size_(size) {}

    bool read_u8(std::uint8_t& out) noexcept;
    bool read_u16(std::uint16_t& out) noexcept;
    bool read_i16(std::int16_t& out) noexcept;
    bool read_u32(std::uint32_t& out) noexcept;
    bool read_u64(std::uint64_t& out) noexcept;
    bool read_f32(float& out) noexcept;
    bool read_bool(bool& out) noexcept;
    bool read_string(std::string& out, std::size_t max_len = 256);

    bool eof() const noexcept { return offset_ == size_; }
    std::size_t remaining() const noexcept { return size_ - offset_; }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t offset_ = 0;
};

std::optional<MsgType> peek_message_type(const std::uint8_t* data, std::size_t size) noexcept;

std::vector<std::uint8_t> encode_hello_req(const HelloReq& msg);
std::optional<HelloReq> decode_hello_req(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_hello_ack(const HelloAck& msg);
std::optional<HelloAck> decode_hello_ack(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_list_matches_req();

std::vector<std::uint8_t> encode_match_list(const MatchListMsg& msg);
std::optional<MatchListMsg> decode_match_list(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_create_match_req(const CreateMatchReq& msg);
std::optional<CreateMatchReq> decode_create_match_req(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_join_match_req(const JoinMatchReq& msg);
std::optional<JoinMatchReq> decode_join_match_req(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_leave_match_req();

std::vector<std::uint8_t> encode_lobby_update_req(const LobbyUpdateReq& msg);
std::optional<LobbyUpdateReq> decode_lobby_update_req(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_lobby_state(const LobbyStateMsg& msg);
std::optional<LobbyStateMsg> decode_lobby_state(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_error(const ErrorMsg& msg);
std::optional<ErrorMsg> decode_error(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_client_input(const ClientInputMsg& msg);
std::optional<ClientInputMsg> decode_client_input(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_world_snapshot(const WorldSnapshotMsg& msg);
std::optional<WorldSnapshotMsg> decode_world_snapshot(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_combat_event(const CombatEventMsg& msg);
std::optional<CombatEventMsg> decode_combat_event(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_leaderboards_req();

std::vector<std::uint8_t> encode_leaderboards(const LeaderboardsMsg& msg);
std::optional<LeaderboardsMsg> decode_leaderboards(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_match_result(const MatchResultMsg& msg);
std::optional<MatchResultMsg> decode_match_result(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_cheat_cmd_req(const CheatCmdReq& msg);
std::optional<CheatCmdReq> decode_cheat_cmd_req(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_lobby_bot_req(const LobbyBotReq& msg);
std::optional<LobbyBotReq> decode_lobby_bot_req(const std::uint8_t* data, std::size_t size);

std::vector<std::uint8_t> encode_pause_req(const PauseReq& msg);
std::optional<PauseReq> decode_pause_req(const std::uint8_t* data, std::size_t size);

} // namespace undying::net
