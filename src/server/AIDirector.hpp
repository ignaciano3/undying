#pragma once

#include "content/ContentRegistry.hpp"
#include "net/Protocol.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace undying::server {

struct DirectorTelemetry {
    int player_count = 1;
    float avg_hp_ratio = 1.0f;
    int downed_or_pinned = 0;
    int active_commons = 0;
    int active_specials = 0;
    float elapsed_sec = 0.0f;
    float squad_x = 240.0f;
};

struct SpawnRequest {
    std::string enemy_id;
    bool from_right_edge = true;
    bool alerted = true;
    float hp_mult = 1.0f;
    float speed_mult = 1.0f;
    float damage_mult = 1.0f;
};

/// Server-side AI Director pacing horde pressure across Build-Up -> Peak -> Relax
/// cycles, scaling dynamically with squad size and stress telemetry.
class AIDirector {
public:
    AIDirector(net::GameMode mode, std::uint32_t seed, const ContentRegistry& registry,
               net::Difficulty difficulty = net::Difficulty::Normal, ThreatDef threat = {});

    std::vector<SpawnRequest> update(float dt, const DirectorTelemetry& telemetry);
    std::vector<SpawnRequest> trigger_witch_horde(int count, const DirectorTelemetry& telemetry);

    int max_commons_for(int players) const noexcept;
    int max_specials_for(int players) const noexcept;

    net::DirectorPhase phase() const noexcept { return phase_; }
    int wave_number() const noexcept { return wave_number_; }
    float phase_timer() const noexcept { return phase_timer_; }

private:
    std::string pick_common_id();
    std::string pick_unlocked_special_id(float elapsed_sec);
    bool choose_right_edge(float squad_x, bool allow_flank);
    void compute_survival_multipliers(float elapsed_sec, float& hp_mult, float& speed_mult, float& dmg_mult) const;

    net::GameMode mode_ = net::GameMode::ClearTheZone;
    const ContentRegistry& registry_;
    DifficultyPreset preset_{};
    ThreatDef threat_{};
    std::mt19937 rng_;

    net::DirectorPhase phase_ = net::DirectorPhase::BuildUp;
    float phase_timer_ = 0.0f;
    float spawn_cooldown_ = 1.5f;
    float special_cooldown_ = 10.0f;
    int wave_number_ = 1;
    bool peak_burst_emitted_ = false;
    bool guaranteed_witch_spawned_ = false;

    std::vector<std::string> common_ids_;
    std::vector<std::pair<std::string, int>> uncommon_pool_; // (enemy_id, director_cost) sorted by cost
    std::vector<std::pair<std::string, int>> rare_pool_;     // (enemy_id, director_cost) sorted by cost
    std::vector<std::pair<std::string, int>> boss_pool_;     // (enemy_id, director_cost) reserved for boss encounters
    std::string witch_id_;
};

} // namespace undying::server
