#pragma once

#include "content/ContentTypes.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace undying {

/// Loads all YAML manifests into deterministic, data-driven registries.
/// Adding new soldiers, weapons, enemies, maps, chunks, or audio playlists
/// requires only adding YAML files under config/.
class ContentRegistry {
public:
    /// Loads server, gameplay, audio, weapons, soldiers, enemies, maps, and chunks
    /// from `config_root`. Throws std::runtime_error on invalid/missing required config.
    void load_from_directory(const std::filesystem::path& config_root);

    const ServerConfig& server_config() const noexcept { return server_config_; }
    const GameplayConfig& gameplay_config() const noexcept { return gameplay_config_; }
    const AudioConfig& audio_config() const noexcept { return audio_config_; }

    const WeaponDef* find_weapon(std::string_view id) const noexcept;
    const SoldierDef* find_soldier(std::string_view id) const noexcept;
    const EnemyDef* find_enemy(std::string_view id) const noexcept;
    const ProjectileDef* find_projectile(std::string_view id) const noexcept;
    const MapDef* find_map(std::string_view id) const noexcept;
    const ChunkDef* find_chunk(std::string_view id) const noexcept;
    const DifficultyPreset& difficulty_preset(std::size_t index) const noexcept;

    const SoldierDef* find_soldier_by_id(ContentId runtime_id) const noexcept {
        return (runtime_id >= 1 && runtime_id <= soldiers_.size()) ? &soldiers_[runtime_id - 1] : nullptr;
    }
    const EnemyDef* find_enemy_by_id(ContentId runtime_id) const noexcept {
        return (runtime_id >= 1 && runtime_id <= enemies_.size()) ? &enemies_[runtime_id - 1] : nullptr;
    }

    const std::vector<WeaponDef>& weapons() const noexcept { return weapons_; }
    const std::vector<SoldierDef>& soldiers() const noexcept { return soldiers_; }
    const std::vector<EnemyDef>& enemies() const noexcept { return enemies_; }
    const std::vector<ProjectileDef>& projectiles() const noexcept { return projectiles_; }
    const std::vector<MapDef>& maps() const noexcept { return maps_; }
    const std::vector<ChunkDef>& chunks() const noexcept { return chunks_; }

    /// Deterministic 64-bit FNV-1a hash of all loaded content manifests,
    /// checked during client-server handshake to prevent mismatched data.
    std::uint64_t manifest_hash() const noexcept { return manifest_hash_; }

private:
    void load_server_config(const std::filesystem::path& file);
    void load_gameplay_config(const std::filesystem::path& file);
    void load_audio_config(const std::filesystem::path& file);
    void load_weapons(const std::filesystem::path& dir);
    void load_soldiers(const std::filesystem::path& dir);
    void load_enemies(const std::filesystem::path& dir);
    void load_projectiles(const std::filesystem::path& dir);
    void load_maps(const std::filesystem::path& dir);
    void load_chunks(const std::filesystem::path& dir);
    void validate_references() const;
    void compute_manifest_hash();

    ServerConfig server_config_{};
    GameplayConfig gameplay_config_{};
    AudioConfig audio_config_{};

    std::vector<WeaponDef> weapons_;
    std::vector<SoldierDef> soldiers_;
    std::vector<EnemyDef> enemies_;
    std::vector<ProjectileDef> projectiles_;
    std::vector<MapDef> maps_;
    std::vector<ChunkDef> chunks_;

    std::unordered_map<std::string, std::size_t> weapon_index_;
    std::unordered_map<std::string, std::size_t> soldier_index_;
    std::unordered_map<std::string, std::size_t> enemy_index_;
    std::unordered_map<std::string, std::size_t> projectile_index_;
    std::unordered_map<std::string, std::size_t> map_index_;
    std::unordered_map<std::string, std::size_t> chunk_index_;

    std::uint64_t manifest_hash_ = 0;
};

/// Largest open vertical corridor across the road after blocking obstacles,
/// sampled every 10 world units along X. Must stay >= 50 on every map/chunk.
float largest_walkable_gap(float width, float road_y_min, float road_y_max,
                           const std::vector<ObstaclePlacement>& obstacles) noexcept;

} // namespace undying
