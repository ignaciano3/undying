#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace undying {

using ContentId = std::uint16_t;

struct WeaponDef {
    ContentId runtime_id = 0;
    std::string id;
    std::string display_name;
    std::string fire_mode; // "burst", "single_pierce", "semi_auto"
    float damage = 10.0f;
    float close_range = 250.0f;
    float max_range = 900.0f;
    float long_range_damage_multiplier = 1.0f;
    int bullets_per_burst = 1;
    int magazine_capacity = 20;
    int max_reserve_ammo = 100; // < 0 means infinite reserve (e.g. sidearm)
    float reload_time_sec = 2.0f;
    float fire_cooldown_sec = 0.25f;
    bool pierces_targets = false;
    float pierce_falloff = 1.0f;
    bool pierces_frontal_guard = false;
    std::string sfx_shot;
    std::string sfx_reload;
};

struct SoldierDef {
    ContentId runtime_id = 0;
    std::string id;
    std::string display_name;
    std::string sprite_dir;
    float max_health = 100.0f;
    float walk_speed = 180.0f;
    float sprint_speed = 290.0f;
    float footprint_half_w = 20.0f;
    float footprint_half_d = 12.0f;
    float height = 96.0f;
    std::string primary_weapon_id;
    std::string sidearm_weapon_id;
    std::string signature_skill_id; // "grenade_kit", "airstrike", etc.
    int starting_frag_grenades = 0;
    int starting_smoke_grenades = 0;
    int max_grenades = 0;
    float skill_cooldown_sec = 0.0f;
};

enum class EnemyCategory : std::uint8_t {
    Normal = 0,
    Uncommon = 1,
    Rare = 2,
    Boss = 3,
};

constexpr std::string_view enemy_category_name(EnemyCategory category) noexcept {
    switch (category) {
        case EnemyCategory::Normal: return "normal";
        case EnemyCategory::Uncommon: return "uncommon";
        case EnemyCategory::Rare: return "rare";
        case EnemyCategory::Boss: return "boss";
    }
    return "normal";
}

constexpr std::optional<EnemyCategory> parse_enemy_category(std::string_view raw) noexcept {
    if (raw == "normal") return EnemyCategory::Normal;
    if (raw == "uncommon") return EnemyCategory::Uncommon;
    if (raw == "rare") return EnemyCategory::Rare;
    if (raw == "boss") return EnemyCategory::Boss;
    return std::nullopt;
}

struct EnemyDef {
    ContentId runtime_id = 0;
    std::string id;
    std::string display_name;
    std::string sprite_dir;
    std::string behavior_profile; // "melee_chaser", "leap_pinner", "scream_summoner", "frontal_guard_charger", "corrosive_spitter"
    EnemyCategory category = EnemyCategory::Normal;

    constexpr bool is_special() const noexcept { return category != EnemyCategory::Normal; }
    constexpr bool is_boss() const noexcept { return category == EnemyCategory::Boss; }
    float max_health = 60.0f;
    float walk_speed = 90.0f;
    float run_speed = 175.0f;
    float damage = 10.0f;
    float attack_range = 42.0f;
    float sight_radius = 450.0f;
    float footprint_half_w = 18.0f;
    float footprint_half_d = 11.0f;
    float height = 92.0f;
    int director_cost = 1;
    std::unordered_map<std::string, float> params; // Extensible per-behavior tuning knobs
};

struct ParallaxLayerDef {
    std::string texture_bright;
    std::string texture_pale;
    float scroll_factor = 1.0f;
    bool is_foreground = false;
};

struct ObstaclePlacement {
    std::string kind;
    float x = 0.0f;
    float y = 0.0f;
    float half_w = 40.0f;
    float half_d = 16.0f;
    bool blocks_bullets = false;
};

struct ThreatDef {
    float spawn_mult = 1.0f;
    float special_cap_mult = 1.0f;
    float loot_mult = 1.0f;
};

struct DifficultyPreset {
    float spawn_count_mult = 1.0f;
    float hp_mult = 1.0f;
    float speed_mult = 1.0f;
    float damage_mult = 1.0f;
    float special_cap_mult = 1.0f;
    float special_cooldown_mult = 1.0f;
    float spawn_cooldown_mult = 1.0f;
    std::array<float, 3> special_unlock_sec{20.0f, 38.0f, 55.0f};
    float special_intro_progress = 0.28f;
    float witch_intro_progress = 0.80f;
    float loot_mult = 1.0f;
};

struct MapDef {
    ContentId runtime_id = 0;
    std::string id;
    std::string display_name;
    std::string theme_dir;
    std::string music_calm_playlist_id;
    std::string music_horde_playlist_id;
    float width = 2880.0f;
    float road_y_min = 410.0f;
    float road_y_max = 575.0f;
    bool circular_wrap = false;
    std::vector<ParallaxLayerDef> layers;
    std::vector<ObstaclePlacement> obstacles;
    ThreatDef threat{};
};

struct ChunkDef {
    ContentId runtime_id = 0;
    std::string id;
    std::string role; // "safe_room_start", "street", "chokepoint", "extraction_finale"
    std::string theme_dir;
    std::string mood = "Bright";
    float width = 1600.0f;
    float road_y_min = 410.0f;
    float road_y_max = 575.0f;
    std::vector<ObstaclePlacement> obstacles;
    int loot_anchor_count = 2;
};

struct ProjectileDef {
    std::string id;

    // Authoritative gameplay tuning
    float damage = 65.0f;
    float blast_radius_x = 220.0f;
    float blast_radius_y = 95.0f;
    float hazard_duration_sec = 0.0f;
    float hazard_dps = 0.0f;
    float knockback_x = 280.0f;
    float knockback_z = 260.0f;

    // Throw / launch ballistics
    float spawn_offset_x = 24.0f;
    float spawn_height_z = 68.0f;
    float throw_speed_x_min = 240.0f;
    float throw_speed_x_max = 700.0f;
    float throw_speed_z_min = 360.0f;
    float throw_speed_z_max = 580.0f;
    float launch_velocity_z = 340.0f;

    // Airstrike drop pattern
    int airstrike_count = 6;
    float airstrike_start_offset_x = -750.0f;
    float airstrike_spacing_x = 300.0f;
    float airstrike_safe_radius_x = 175.0f;
    float airstrike_map_margin = 100.0f;
    float airstrike_drop_z = 760.0f;
    float airstrike_drop_z_step = 115.0f;
    float airstrike_fall_speed_z = 140.0f;

    // Bot friendly-fire safety padding added to blast radii
    float ai_safe_margin_x = 35.0f;
    float ai_safe_margin_y = 17.0f;

    // Presentation
    std::string visual_kind = "frag_grenade";
    float visual_radius = 7.0f;
    std::array<std::uint8_t, 4> visual_color{150, 220, 90, 255};
    bool visual_rotates = true;
    float visual_rotation_deg_per_sec = 360.0f;
};

struct AudioPlaylistDef {
    std::string id;
    std::vector<std::string> tracks;
};

struct AudioConfig {
    float master_volume = 0.8f;
    float music_volume = 0.6f;
    float sfx_volume = 0.9f;
    int max_simultaneous_sfx = 16;
    float default_sfx_cooldown_sec = 0.05f;
    std::unordered_map<std::string, AudioPlaylistDef> playlists;
    std::unordered_map<std::string, std::string> sfx_files;
};

struct ServerConfig {
    std::uint16_t port = 7777;
    int max_clients = 32;
    int max_matches = 8;
    int tick_rate_hz = 60;
    int snapshot_rate_hz = 25;
    bool enable_cheats = false;
    std::string persistence_dir = "data";
};

struct GameplayConfig {
    float depth_speed_ratio = 0.65f;
    float min_depth_scale = 0.74f;
    float max_depth_scale = 1.08f;
    float downed_bleedout_sec = 30.0f;
    float revive_channel_sec = 3.0f;
    float revive_health_ratio = 0.5f;
    int max_downs_before_death = 3;
    float shove_cooldown_sec = 0.35f;
    float shove_damage = 25.0f;
    float shove_knockback = 260.0f;
    float friendly_fire_grenade_multiplier = 0.5f;
    float ammo_resupply_interval_sec = 60.0f; // Per living human player; scales linearly with squad size.
    int survival_map_repeats = 3;
    std::array<DifficultyPreset, 4> difficulties{};
};

/// Extensible player loadout payload (ready to carry unlocked skill tree nodes in the future).
struct PlayerLoadout {
    std::string soldier_id;
    std::vector<std::string> unlocked_skill_ids;
};

} // namespace undying
