#include "content/ContentRegistry.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace undying {

namespace {

std::vector<std::filesystem::path> sorted_yaml_files(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> files;
    if (!std::filesystem::exists(dir)) {
        return files;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const auto ext = entry.path().extension().string();
        if (ext == ".yaml" || ext == ".yml") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

template <typename T>
T read_or(const YAML::Node& node, const char* key, T fallback) {
    if (node && node[key] && !node[key].IsNull()) {
        return node[key].as<T>();
    }
    return fallback;
}

std::string read_required_string(const YAML::Node& node, const char* key, const std::filesystem::path& file) {
    if (!node || !node[key] || node[key].IsNull()) {
        throw std::runtime_error("Missing required key '" + std::string(key) + "' in " + file.string());
    }
    return node[key].as<std::string>();
}

void fnv1a_mix(std::uint64_t& hash, std::string_view data) noexcept {
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    for (unsigned char c : data) {
        hash ^= static_cast<std::uint64_t>(c);
        hash *= kPrime;
    }
    hash ^= 0xFFU;
    hash *= kPrime;
}

std::vector<ObstaclePlacement> parse_obstacles(const YAML::Node& node) {
    std::vector<ObstaclePlacement> result;
    if (!node || !node.IsSequence()) {
        return result;
    }
    for (const auto& item : node) {
        ObstaclePlacement obs;
        obs.kind = read_or<std::string>(item, "kind", "crater");
        obs.x = read_or<float>(item, "x", 0.0f);
        obs.y = read_or<float>(item, "y", 0.0f);
        obs.half_w = read_or<float>(item, "half_w", 40.0f);
        obs.half_d = read_or<float>(item, "half_d", 16.0f);
        obs.blocks_bullets = read_or<bool>(item, "blocks_bullets", false);
        result.push_back(std::move(obs));
    }
    return result;
}

ThreatDef parse_threat(const YAML::Node& node) {
    ThreatDef threat;
    if (!node || !node.IsMap()) {
        return threat;
    }
    threat.spawn_mult = read_or<float>(node, "spawn_mult", threat.spawn_mult);
    threat.special_cap_mult = read_or<float>(node, "special_cap_mult", threat.special_cap_mult);
    threat.loot_mult = read_or<float>(node, "loot_mult", threat.loot_mult);
    return threat;
}

DifficultyPreset parse_difficulty_preset(const YAML::Node& node) {
    DifficultyPreset preset; // Normal defaults
    if (!node || !node.IsMap()) {
        return preset;
    }
    preset.spawn_count_mult = read_or<float>(node, "spawn_count_mult", preset.spawn_count_mult);
    preset.hp_mult = read_or<float>(node, "hp_mult", preset.hp_mult);
    preset.speed_mult = read_or<float>(node, "speed_mult", preset.speed_mult);
    preset.damage_mult = read_or<float>(node, "damage_mult", preset.damage_mult);
    preset.special_cap_mult = read_or<float>(node, "special_cap_mult", preset.special_cap_mult);
    preset.special_cooldown_mult = read_or<float>(node, "special_cooldown_mult", preset.special_cooldown_mult);
    preset.spawn_cooldown_mult = read_or<float>(node, "spawn_cooldown_mult", preset.spawn_cooldown_mult);
    preset.special_intro_progress = read_or<float>(node, "special_intro_progress", preset.special_intro_progress);
    preset.witch_intro_progress = read_or<float>(node, "witch_intro_progress", preset.witch_intro_progress);
    preset.loot_mult = read_or<float>(node, "loot_mult", preset.loot_mult);
    if (const auto seq = node["special_unlock_sec"]; seq && seq.IsSequence() && seq.size() == 3) {
        for (std::size_t i = 0; i < 3; ++i) {
            preset.special_unlock_sec[i] = seq[i].as<float>();
        }
    }
    return preset;
}

} // namespace

void ContentRegistry::load_from_directory(const std::filesystem::path& config_root) {
    if (!std::filesystem::exists(config_root)) {
        throw std::runtime_error("Config directory does not exist: " + config_root.string());
    }

    weapons_.clear();
    soldiers_.clear();
    enemies_.clear();
    projectiles_.clear();
    maps_.clear();
    chunks_.clear();
    weapon_index_.clear();
    soldier_index_.clear();
    enemy_index_.clear();
    projectile_index_.clear();
    map_index_.clear();
    chunk_index_.clear();

    load_server_config(config_root / "server.yaml");
    load_gameplay_config(config_root / "gameplay.yaml");
    load_audio_config(config_root / "audio.yaml");
    load_weapons(config_root / "weapons");
    load_soldiers(config_root / "soldiers");
    load_enemies(config_root / "enemies");
    load_projectiles(config_root / "projectiles");
    load_maps(config_root / "maps");
    load_chunks(config_root / "chunks");

    validate_references();
    compute_manifest_hash();
}

void ContentRegistry::load_server_config(const std::filesystem::path& file) {
    if (!std::filesystem::exists(file)) {
        return;
    }
    const YAML::Node root = YAML::LoadFile(file.string());
    server_config_.port = read_or<std::uint16_t>(root, "port", server_config_.port);
    server_config_.max_clients = read_or<int>(root, "max_clients", server_config_.max_clients);
    server_config_.max_matches = read_or<int>(root, "max_matches", server_config_.max_matches);
    server_config_.tick_rate_hz = read_or<int>(root, "tick_rate_hz", server_config_.tick_rate_hz);
    server_config_.snapshot_rate_hz = read_or<int>(root, "snapshot_rate_hz", server_config_.snapshot_rate_hz);
    server_config_.enable_cheats = read_or<bool>(root, "enable_cheats", server_config_.enable_cheats);
    server_config_.persistence_dir = read_or<std::string>(root, "persistence_dir", server_config_.persistence_dir);
}

void ContentRegistry::load_gameplay_config(const std::filesystem::path& file) {
    if (!std::filesystem::exists(file)) {
        return;
    }
    const YAML::Node root = YAML::LoadFile(file.string());
    gameplay_config_.depth_speed_ratio = read_or<float>(root, "depth_speed_ratio", gameplay_config_.depth_speed_ratio);
    gameplay_config_.min_depth_scale = read_or<float>(root, "min_depth_scale", gameplay_config_.min_depth_scale);
    gameplay_config_.max_depth_scale = read_or<float>(root, "max_depth_scale", gameplay_config_.max_depth_scale);
    gameplay_config_.downed_bleedout_sec = read_or<float>(root, "downed_bleedout_sec", gameplay_config_.downed_bleedout_sec);
    gameplay_config_.revive_channel_sec = read_or<float>(root, "revive_channel_sec", gameplay_config_.revive_channel_sec);
    gameplay_config_.revive_health_ratio = read_or<float>(root, "revive_health_ratio", gameplay_config_.revive_health_ratio);
    gameplay_config_.max_downs_before_death = read_or<int>(root, "max_downs_before_death", gameplay_config_.max_downs_before_death);
    gameplay_config_.shove_cooldown_sec = read_or<float>(root, "shove_cooldown_sec", gameplay_config_.shove_cooldown_sec);
    gameplay_config_.shove_damage = read_or<float>(root, "shove_damage", gameplay_config_.shove_damage);
    gameplay_config_.shove_knockback = read_or<float>(root, "shove_knockback", gameplay_config_.shove_knockback);
    gameplay_config_.friendly_fire_grenade_multiplier =
        read_or<float>(root, "friendly_fire_grenade_multiplier", gameplay_config_.friendly_fire_grenade_multiplier);
    gameplay_config_.ammo_resupply_interval_sec =
        read_or<float>(root, "ammo_resupply_interval_sec", gameplay_config_.ammo_resupply_interval_sec);
    gameplay_config_.survival_map_repeats =
        std::clamp(read_or<int>(root, "survival_map_repeats", gameplay_config_.survival_map_repeats), 1, 10);
    if (const auto diff = root["difficulty"]; diff && diff.IsMap()) {
        gameplay_config_.difficulties[0] = parse_difficulty_preset(diff["easy"]);
        gameplay_config_.difficulties[1] = parse_difficulty_preset(diff["normal"]);
        gameplay_config_.difficulties[2] = parse_difficulty_preset(diff["hard"]);
        gameplay_config_.difficulties[3] = parse_difficulty_preset(diff["nightmare"]);
    }
}

void ContentRegistry::load_audio_config(const std::filesystem::path& file) {
    audio_config_ = AudioConfig{};
    if (!std::filesystem::exists(file)) {
        return;
    }
    const YAML::Node root = YAML::LoadFile(file.string());
    audio_config_.master_volume = read_or<float>(root, "master_volume", audio_config_.master_volume);
    audio_config_.music_volume = read_or<float>(root, "music_volume", audio_config_.music_volume);
    audio_config_.sfx_volume = read_or<float>(root, "sfx_volume", audio_config_.sfx_volume);
    audio_config_.max_simultaneous_sfx = read_or<int>(root, "max_simultaneous_sfx", audio_config_.max_simultaneous_sfx);
    audio_config_.default_sfx_cooldown_sec =
        read_or<float>(root, "default_sfx_cooldown_sec", audio_config_.default_sfx_cooldown_sec);

    if (root["playlists"] && root["playlists"].IsMap()) {
        for (const auto& kv : root["playlists"]) {
            AudioPlaylistDef playlist;
            playlist.id = kv.first.as<std::string>();
            if (kv.second.IsSequence()) {
                for (const auto& track : kv.second) {
                    playlist.tracks.push_back(track.as<std::string>());
                }
            }
            audio_config_.playlists[playlist.id] = std::move(playlist);
        }
    }

    if (root["sfx"] && root["sfx"].IsMap()) {
        for (const auto& kv : root["sfx"]) {
            audio_config_.sfx_files[kv.first.as<std::string>()] = kv.second.as<std::string>();
        }
    }
}

void ContentRegistry::load_weapons(const std::filesystem::path& dir) {
    for (const auto& file : sorted_yaml_files(dir)) {
        const YAML::Node root = YAML::LoadFile(file.string());
        WeaponDef w;
        w.id = read_required_string(root, "id", file);
        w.display_name = read_or<std::string>(root, "display_name", w.id);
        w.fire_mode = read_or<std::string>(root, "fire_mode", "semi_auto");
        w.damage = read_or<float>(root, "damage", w.damage);
        w.close_range = read_or<float>(root, "close_range", w.close_range);
        w.max_range = read_or<float>(root, "max_range", w.max_range);
        w.long_range_damage_multiplier = read_or<float>(root, "long_range_damage_multiplier", w.long_range_damage_multiplier);
        w.bullets_per_burst = read_or<int>(root, "bullets_per_burst", w.bullets_per_burst);
        w.magazine_capacity = read_or<int>(root, "magazine_capacity", w.magazine_capacity);
        w.max_reserve_ammo = read_or<int>(root, "max_reserve_ammo", w.max_reserve_ammo);
        w.reload_time_sec = read_or<float>(root, "reload_time_sec", w.reload_time_sec);
        w.fire_cooldown_sec = read_or<float>(root, "fire_cooldown_sec", w.fire_cooldown_sec);
        w.pierces_targets = read_or<bool>(root, "pierces_targets", w.pierces_targets);
        w.pierce_falloff = read_or<float>(root, "pierce_falloff", w.pierce_falloff);
        w.pierces_frontal_guard = read_or<bool>(root, "pierces_frontal_guard", w.pierces_frontal_guard);
        w.sfx_shot = read_or<std::string>(root, "sfx_shot", "");
        w.sfx_reload = read_or<std::string>(root, "sfx_reload", "");
        weapons_.push_back(std::move(w));
    }

    std::sort(weapons_.begin(), weapons_.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    for (std::size_t i = 0; i < weapons_.size(); ++i) {
        weapons_[i].runtime_id = static_cast<ContentId>(i + 1);
        weapon_index_[weapons_[i].id] = i;
    }
}

void ContentRegistry::load_soldiers(const std::filesystem::path& dir) {
    for (const auto& file : sorted_yaml_files(dir)) {
        const YAML::Node root = YAML::LoadFile(file.string());
        SoldierDef s;
        s.id = read_required_string(root, "id", file);
        s.display_name = read_or<std::string>(root, "display_name", s.id);
        s.sprite_dir = read_required_string(root, "sprite_dir", file);
        s.max_health = read_or<float>(root, "max_health", s.max_health);
        s.walk_speed = read_or<float>(root, "walk_speed", s.walk_speed);
        s.sprint_speed = read_or<float>(root, "sprint_speed", s.sprint_speed);
        s.footprint_half_w = read_or<float>(root, "footprint_half_w", s.footprint_half_w);
        s.footprint_half_d = read_or<float>(root, "footprint_half_d", s.footprint_half_d);
        s.height = read_or<float>(root, "height", s.height);
        s.primary_weapon_id = read_required_string(root, "primary_weapon", file);
        s.sidearm_weapon_id = read_or<std::string>(root, "sidearm_weapon", "sidearm_pistol");
        s.signature_skill_id = read_or<std::string>(root, "signature_skill", "grenade_kit");
        s.starting_frag_grenades = read_or<int>(root, "starting_frag_grenades", s.starting_frag_grenades);
        s.starting_smoke_grenades = read_or<int>(root, "starting_smoke_grenades", s.starting_smoke_grenades);
        s.max_grenades = read_or<int>(root, "max_grenades", s.max_grenades);
        s.skill_cooldown_sec = read_or<float>(root, "skill_cooldown_sec", s.skill_cooldown_sec);
        soldiers_.push_back(std::move(s));
    }

    std::sort(soldiers_.begin(), soldiers_.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    for (std::size_t i = 0; i < soldiers_.size(); ++i) {
        soldiers_[i].runtime_id = static_cast<ContentId>(i + 1);
        soldier_index_[soldiers_[i].id] = i;
    }
}

void ContentRegistry::load_enemies(const std::filesystem::path& dir) {
    for (const auto& file : sorted_yaml_files(dir)) {
        const YAML::Node root = YAML::LoadFile(file.string());
        EnemyDef e;
        e.id = read_required_string(root, "id", file);
        e.display_name = read_or<std::string>(root, "display_name", e.id);
        e.sprite_dir = read_required_string(root, "sprite_dir", file);
        e.behavior_profile = read_or<std::string>(root, "behavior_profile", "melee_chaser");
        const std::string raw_category = read_or<std::string>(root, "category", "normal");
        const auto parsed_category = parse_enemy_category(raw_category);
        if (!parsed_category) {
            throw std::runtime_error("Unknown enemy category '" + raw_category + "' in " + file.string());
        }
        e.category = *parsed_category;
        e.max_health = read_or<float>(root, "max_health", e.max_health);
        e.walk_speed = read_or<float>(root, "walk_speed", e.walk_speed);
        e.run_speed = read_or<float>(root, "run_speed", e.run_speed);
        e.damage = read_or<float>(root, "damage", e.damage);
        e.attack_range = read_or<float>(root, "attack_range", e.attack_range);
        e.sight_radius = read_or<float>(root, "sight_radius", e.sight_radius);
        e.footprint_half_w = read_or<float>(root, "footprint_half_w", e.footprint_half_w);
        e.footprint_half_d = read_or<float>(root, "footprint_half_d", e.footprint_half_d);
        e.height = read_or<float>(root, "height", e.height);
        e.director_cost = read_or<int>(root, "director_cost", e.director_cost);
        if (root["params"] && root["params"].IsMap()) {
            for (const auto& kv : root["params"]) {
                e.params[kv.first.as<std::string>()] = kv.second.as<float>();
            }
        }
        enemies_.push_back(std::move(e));
    }

    std::sort(enemies_.begin(), enemies_.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    for (std::size_t i = 0; i < enemies_.size(); ++i) {
        enemies_[i].runtime_id = static_cast<ContentId>(i + 1);
        enemy_index_[enemies_[i].id] = i;
    }
}

void ContentRegistry::load_projectiles(const std::filesystem::path& dir) {
    for (const auto& file : sorted_yaml_files(dir)) {
        const YAML::Node root = YAML::LoadFile(file.string());
        ProjectileDef p;
        p.id = read_required_string(root, "id", file);
        p.damage = read_or<float>(root, "damage", p.damage);
        p.blast_radius_x = read_or<float>(root, "blast_radius_x", p.blast_radius_x);
        p.blast_radius_y = read_or<float>(root, "blast_radius_y", p.blast_radius_y);
        p.hazard_duration_sec = read_or<float>(root, "hazard_duration_sec", p.hazard_duration_sec);
        p.hazard_dps = read_or<float>(root, "hazard_dps", p.hazard_dps);
        p.knockback_x = read_or<float>(root, "knockback_x", p.knockback_x);
        p.knockback_z = read_or<float>(root, "knockback_z", p.knockback_z);
        p.spawn_offset_x = read_or<float>(root, "spawn_offset_x", p.spawn_offset_x);
        p.spawn_height_z = read_or<float>(root, "spawn_height_z", p.spawn_height_z);
        p.throw_speed_x_min = read_or<float>(root, "throw_speed_x_min", p.throw_speed_x_min);
        p.throw_speed_x_max = read_or<float>(root, "throw_speed_x_max", p.throw_speed_x_max);
        p.throw_speed_z_min = read_or<float>(root, "throw_speed_z_min", p.throw_speed_z_min);
        p.throw_speed_z_max = read_or<float>(root, "throw_speed_z_max", p.throw_speed_z_max);
        p.launch_velocity_z = read_or<float>(root, "launch_velocity_z", p.launch_velocity_z);
        p.airstrike_count = read_or<int>(root, "airstrike_count", p.airstrike_count);
        p.airstrike_start_offset_x = read_or<float>(root, "airstrike_start_offset_x", p.airstrike_start_offset_x);
        p.airstrike_spacing_x = read_or<float>(root, "airstrike_spacing_x", p.airstrike_spacing_x);
        p.airstrike_safe_radius_x = read_or<float>(root, "airstrike_safe_radius_x", p.airstrike_safe_radius_x);
        p.airstrike_map_margin = read_or<float>(root, "airstrike_map_margin", p.airstrike_map_margin);
        p.airstrike_drop_z = read_or<float>(root, "airstrike_drop_z", p.airstrike_drop_z);
        p.airstrike_drop_z_step = read_or<float>(root, "airstrike_drop_z_step", p.airstrike_drop_z_step);
        p.airstrike_fall_speed_z = read_or<float>(root, "airstrike_fall_speed_z", p.airstrike_fall_speed_z);
        p.ai_safe_margin_x = read_or<float>(root, "ai_safe_margin_x", p.ai_safe_margin_x);
        p.ai_safe_margin_y = read_or<float>(root, "ai_safe_margin_y", p.ai_safe_margin_y);
        p.visual_kind = read_or<std::string>(root, "visual_kind", p.visual_kind);
        p.visual_radius = read_or<float>(root, "visual_radius", p.visual_radius);
        p.visual_rotates = read_or<bool>(root, "visual_rotates", p.visual_rotates);
        p.visual_rotation_deg_per_sec =
            read_or<float>(root, "visual_rotation_deg_per_sec", p.visual_rotation_deg_per_sec);
        if (const auto color = root["visual_color"]; color && color.IsSequence() && color.size() == 4) {
            for (std::size_t i = 0; i < 4; ++i) {
                p.visual_color[i] = static_cast<std::uint8_t>(
                    std::clamp(color[i].as<int>(), 0, 255));
            }
        }
        projectiles_.push_back(std::move(p));
    }

    std::sort(projectiles_.begin(), projectiles_.end(),
              [](const auto& a, const auto& b) { return a.id < b.id; });
    for (std::size_t i = 0; i < projectiles_.size(); ++i) {
        projectile_index_[projectiles_[i].id] = i;
    }
}

void ContentRegistry::load_maps(const std::filesystem::path& dir) {
    for (const auto& file : sorted_yaml_files(dir)) {
        const YAML::Node root = YAML::LoadFile(file.string());
        MapDef m;
        m.id = read_required_string(root, "id", file);
        m.display_name = read_or<std::string>(root, "display_name", m.id);
        m.theme_dir = read_or<std::string>(root, "theme_dir", "");
        const std::string legacy_playlist = read_or<std::string>(root, "music_playlist", "default");
        m.music_calm_playlist_id = read_or<std::string>(root, "music_calm_playlist", legacy_playlist);
        m.music_horde_playlist_id = read_or<std::string>(root, "music_horde_playlist", "combat_horde");
        m.width = read_or<float>(root, "width", m.width);
        m.road_y_min = read_or<float>(root, "road_y_min", m.road_y_min);
        m.road_y_max = read_or<float>(root, "road_y_max", m.road_y_max);
        m.circular_wrap = read_or<bool>(root, "circular_wrap", m.circular_wrap);
        if (root["layers"] && root["layers"].IsSequence()) {
            for (const auto& layer_node : root["layers"]) {
                ParallaxLayerDef layer;
                layer.texture_bright = read_or<std::string>(layer_node, "bright", "");
                layer.texture_pale = read_or<std::string>(layer_node, "pale", layer.texture_bright);
                layer.scroll_factor = read_or<float>(layer_node, "scroll_factor", 1.0f);
                layer.is_foreground = read_or<bool>(layer_node, "foreground", false);
                m.layers.push_back(std::move(layer));
            }
        }
        m.obstacles = parse_obstacles(root["obstacles"]);
        m.threat = parse_threat(root["threat"]);
        maps_.push_back(std::move(m));
    }

    std::sort(maps_.begin(), maps_.end(), [](const auto& a, const auto& b) {
        if (a.threat.spawn_mult != b.threat.spawn_mult) {
            return a.threat.spawn_mult < b.threat.spawn_mult;
        }
        return a.id < b.id;
    });
    for (std::size_t i = 0; i < maps_.size(); ++i) {
        maps_[i].runtime_id = static_cast<ContentId>(i + 1);
        map_index_[maps_[i].id] = i;
    }
}

void ContentRegistry::load_chunks(const std::filesystem::path& dir) {
    for (const auto& file : sorted_yaml_files(dir)) {
        const YAML::Node root = YAML::LoadFile(file.string());
        ChunkDef c;
        c.id = read_required_string(root, "id", file);
        c.role = read_or<std::string>(root, "role", "street");
        c.theme_dir = read_or<std::string>(root, "theme_dir", "");
        c.mood = read_or<std::string>(root, "mood", "Bright");
        c.width = read_or<float>(root, "width", c.width);
        c.road_y_min = read_or<float>(root, "road_y_min", c.road_y_min);
        c.road_y_max = read_or<float>(root, "road_y_max", c.road_y_max);
        c.loot_anchor_count = read_or<int>(root, "loot_anchor_count", c.loot_anchor_count);
        c.obstacles = parse_obstacles(root["obstacles"]);
        chunks_.push_back(std::move(c));
    }

    std::sort(chunks_.begin(), chunks_.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    for (std::size_t i = 0; i < chunks_.size(); ++i) {
        chunks_[i].runtime_id = static_cast<ContentId>(i + 1);
        chunk_index_[chunks_[i].id] = i;
    }
}

void ContentRegistry::validate_references() const {
    for (const auto& m : maps_) {
        if (largest_walkable_gap(m.width, m.road_y_min, m.road_y_max, m.obstacles) < 50.0f) {
            throw std::runtime_error("Map '" + m.id + "' blocks the road");
        }
        if (!audio_config_.playlists.empty()) {
            if (!audio_config_.playlists.contains(m.music_calm_playlist_id)) {
                throw std::runtime_error("Map '" + m.id + "' references unknown music_calm_playlist '" +
                                         m.music_calm_playlist_id + "'");
            }
            if (!audio_config_.playlists.contains(m.music_horde_playlist_id)) {
                throw std::runtime_error("Map '" + m.id + "' references unknown music_horde_playlist '" +
                                         m.music_horde_playlist_id + "'");
            }
        }
    }
    for (const auto& c : chunks_) {
        if (largest_walkable_gap(c.width, c.road_y_min, c.road_y_max, c.obstacles) < 50.0f) {
            throw std::runtime_error("Chunk '" + c.id + "' blocks the road");
        }
    }
    for (const auto& s : soldiers_) {
        if (!find_weapon(s.primary_weapon_id)) {
            throw std::runtime_error("Soldier '" + s.id + "' references unknown primary_weapon '" +
                                     s.primary_weapon_id + "'");
        }
        if (!s.sidearm_weapon_id.empty() && !find_weapon(s.sidearm_weapon_id)) {
            throw std::runtime_error("Soldier '" + s.id + "' references unknown sidearm_weapon '" +
                                     s.sidearm_weapon_id + "'");
        }
    }
    for (const std::string_view required : {"frag_grenade", "smoke_grenade", "airstrike_bomb", "venom_ball"}) {
        if (!find_projectile(required)) {
            throw std::runtime_error("Missing required projectile config '" + std::string(required) +
                                     "' under config/projectiles");
        }
    }
}

void ContentRegistry::compute_manifest_hash() {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto& w : weapons_) {
        fnv1a_mix(hash, "W:" + w.id + ":" + w.fire_mode);
    }
    for (const auto& s : soldiers_) {
        fnv1a_mix(hash, "S:" + s.id + ":" + s.primary_weapon_id + ":" + s.signature_skill_id);
    }
    for (const auto& e : enemies_) {
        fnv1a_mix(hash, "E:" + e.id + ":" + e.behavior_profile + ":" + std::string(enemy_category_name(e.category)));
    }
    for (const auto& p : projectiles_) {
        fnv1a_mix(hash, "P:" + p.id + ":" + p.visual_kind);
    }
    for (const auto& m : maps_) {
        fnv1a_mix(hash, "M:" + m.id);
    }
    for (const auto& c : chunks_) {
        fnv1a_mix(hash, "C:" + c.id + ":" + c.role);
    }
    manifest_hash_ = hash;
}

const WeaponDef* ContentRegistry::find_weapon(std::string_view id) const noexcept {
    const auto it = weapon_index_.find(std::string(id));
    return it == weapon_index_.end() ? nullptr : &weapons_[it->second];
}

const SoldierDef* ContentRegistry::find_soldier(std::string_view id) const noexcept {
    const auto it = soldier_index_.find(std::string(id));
    return it == soldier_index_.end() ? nullptr : &soldiers_[it->second];
}

const EnemyDef* ContentRegistry::find_enemy(std::string_view id) const noexcept {
    const auto it = enemy_index_.find(std::string(id));
    return it == enemy_index_.end() ? nullptr : &enemies_[it->second];
}

const ProjectileDef* ContentRegistry::find_projectile(std::string_view id) const noexcept {
    const auto it = projectile_index_.find(std::string(id));
    return it == projectile_index_.end() ? nullptr : &projectiles_[it->second];
}

const MapDef* ContentRegistry::find_map(std::string_view id) const noexcept {
    const auto it = map_index_.find(std::string(id));
    return it == map_index_.end() ? nullptr : &maps_[it->second];
}

const ChunkDef* ContentRegistry::find_chunk(std::string_view id) const noexcept {
    const auto it = chunk_index_.find(std::string(id));
    return it == chunk_index_.end() ? nullptr : &chunks_[it->second];
}

const DifficultyPreset& ContentRegistry::difficulty_preset(std::size_t index) const noexcept {
    return gameplay_config_.difficulties[std::min<std::size_t>(index, gameplay_config_.difficulties.size() - 1)];
}

float largest_walkable_gap(float width, float road_y_min, float road_y_max,
                           const std::vector<ObstaclePlacement>& obstacles) noexcept {
    if (road_y_max <= road_y_min) {
        return 0.0f;
    }
    float worst = road_y_max - road_y_min;
    constexpr float kStep = 10.0f;
    for (float x = 0.0f; x <= width + 0.001f; x += kStep) {
        std::vector<std::pair<float, float>> intervals;
        for (const auto& o : obstacles) {
            if (x < o.x - o.half_w || x > o.x + o.half_w) {
                continue;
            }
            const float lo = std::max(road_y_min, o.y - o.half_d);
            const float hi = std::min(road_y_max, o.y + o.half_d);
            if (hi > lo) {
                intervals.emplace_back(lo, hi);
            }
        }
        std::sort(intervals.begin(), intervals.end());
        float cursor = road_y_min;
        float gap_at_x = 0.0f;
        for (const auto& [lo, hi] : intervals) {
            if (lo > cursor) {
                gap_at_x = std::max(gap_at_x, lo - cursor);
            }
            cursor = std::max(cursor, hi);
        }
        gap_at_x = std::max(gap_at_x, road_y_max - cursor);
        worst = std::min(worst, gap_at_x);
    }
    return worst;
}

} // namespace undying
