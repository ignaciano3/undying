#include "AIDirector.hpp"

#include <algorithm>
#include <cmath>

namespace undying::server {

namespace {

constexpr float kBuildUpDurationSec = 14.0f;
constexpr float kPeakDurationSec = 16.0f;
constexpr float kRelaxDurationSec = 8.0f;
constexpr float kLeftFlankSafeX = 1250.0f; // Never spawn behind players while near the left start

} // namespace

AIDirector::AIDirector(net::GameMode mode, std::uint32_t seed, const ContentRegistry& registry,
                       net::Difficulty difficulty, ThreatDef threat)
    : mode_(mode), registry_(registry), preset_(registry.difficulty_preset(static_cast<std::size_t>(difficulty))),
      threat_(threat), rng_(seed == 0 ? 1337U : seed) {
    for (const auto& e : registry_.enemies()) {
        if (e.is_special) {
            special_pool_.emplace_back(e.id, e.director_cost);
            if (e.behavior_profile == "scream_summoner" && witch_id_.empty()) {
                witch_id_ = e.id;
            }
        } else {
            common_ids_.push_back(e.id);
        }
    }
    std::sort(special_pool_.begin(), special_pool_.end(),
              [](const auto& a, const auto& b) { return a.second < b.second; });

    if (common_ids_.empty() && !registry_.enemies().empty()) {
        common_ids_.push_back(registry_.enemies().front().id);
    }
}

int AIDirector::max_commons_for(int players) const noexcept {
    const int wave_term = (mode_ == net::GameMode::Survival) ? 2 * wave_number_ : 0;
    const float scale = preset_.spawn_count_mult * threat_.spawn_mult;
    return std::max(1, static_cast<int>(std::lround((6 + 3 * players + wave_term) * scale)));
}

int AIDirector::max_specials_for(int players) const noexcept {
    const int raw = static_cast<int>(
        std::lround((1 + players) * preset_.special_cap_mult * threat_.special_cap_mult));
    return std::clamp(raw, 1, 8);
}

int AIDirector::max_unlocked_special_cost(float elapsed_sec) const noexcept {
    if (elapsed_sec < preset_.special_unlock_sec[0]) {
        return 0; // Common infected only
    }
    if (elapsed_sec < preset_.special_unlock_sec[1]) {
        return 4;
    }
    if (elapsed_sec < preset_.special_unlock_sec[2]) {
        return 5;
    }
    return 100; // All registered special infected unlocked
}

std::string AIDirector::pick_common_id() {
    if (common_ids_.empty()) {
        return "";
    }
    std::uniform_int_distribution<std::size_t> dist(0, common_ids_.size() - 1);
    return common_ids_[dist(rng_)];
}

std::string AIDirector::pick_unlocked_special_id(float elapsed_sec) {
    const int max_cost = max_unlocked_special_cost(elapsed_sec);
    if (max_cost <= 0 || special_pool_.empty()) {
        return "";
    }

    std::vector<std::string_view> eligible;
    for (const auto& [id, cost] : special_pool_) {
        if (cost <= max_cost) {
            eligible.push_back(id);
        }
    }
    if (eligible.empty()) {
        return "";
    }
    std::uniform_int_distribution<std::size_t> dist(0, eligible.size() - 1);
    return std::string(eligible[dist(rng_)]);
}

bool AIDirector::choose_right_edge(float squad_x, bool allow_flank) {
    if (!allow_flank || squad_x < kLeftFlankSafeX) {
        return true; // Always spawn ahead (right) near the left starting area
    }
    // 75% ahead on the right, 25% rear flank once deep into the street
    std::uniform_int_distribution<int> roll(0, 3);
    return roll(rng_) != 0;
}

void AIDirector::compute_survival_multipliers(float elapsed_sec, float& hp_mult, float& speed_mult,
                                              float& dmg_mult) const {
    if (mode_ != net::GameMode::Survival) {
        hp_mult = 1.0f;
        speed_mult = 1.0f;
        dmg_mult = 1.0f;
        return;
    }
    const float minutes = elapsed_sec / 60.0f;
    hp_mult = 1.0f + minutes * 0.22f;
    speed_mult = std::min(1.55f, 1.0f + minutes * 0.08f);
    dmg_mult = 1.0f + minutes * 0.16f;
}

std::vector<SpawnRequest> AIDirector::trigger_witch_horde(int count, const DirectorTelemetry& telemetry) {
    std::vector<SpawnRequest> out;
    phase_ = net::DirectorPhase::Peak;
    phase_timer_ = 0.0f;
    peak_burst_emitted_ = true;

    float hp_m = 1.0f, spd_m = 1.0f, dmg_m = 1.0f;
    compute_survival_multipliers(telemetry.elapsed_sec, hp_m, spd_m, dmg_m);

    const float count_scale = preset_.spawn_count_mult * threat_.spawn_mult;
    const int scaled_count = std::max(
        2, static_cast<int>(std::lround((count + (telemetry.player_count - 1) * 2) * count_scale)));
    for (int i = 0; i < scaled_count; ++i) {
        const std::string id = pick_common_id();
        if (!id.empty()) {
            const bool from_right = (telemetry.squad_x < kLeftFlankSafeX) ? true : ((i % 2) == 0);
            out.push_back({id, from_right, true, hp_m, spd_m * 1.12f, dmg_m});
        }
    }
    return out;
}

std::vector<SpawnRequest> AIDirector::update(float dt, const DirectorTelemetry& telemetry) {
    std::vector<SpawnRequest> out;
    phase_timer_ += dt;
    spawn_cooldown_ = std::max(0.0f, spawn_cooldown_ - dt);
    special_cooldown_ = std::max(0.0f, special_cooldown_ - dt);

    const int players = std::max(1, telemetry.player_count);
    const bool high_stress =
        (telemetry.downed_or_pinned >= std::max(1, (players + 1) / 2)) || (telemetry.avg_hp_ratio < 0.32f);

    switch (phase_) {
        case net::DirectorPhase::BuildUp:
            if (phase_timer_ >= kBuildUpDurationSec) {
                phase_ = net::DirectorPhase::Peak;
                phase_timer_ = 0.0f;
                peak_burst_emitted_ = false;
            }
            break;

        case net::DirectorPhase::Peak:
            if (phase_timer_ >= kPeakDurationSec || (phase_timer_ >= 6.0f && high_stress)) {
                phase_ = net::DirectorPhase::Relax;
                phase_timer_ = 0.0f;
            }
            break;

        case net::DirectorPhase::Relax:
            if (phase_timer_ >= kRelaxDurationSec) {
                phase_ = net::DirectorPhase::BuildUp;
                phase_timer_ = 0.0f;
                ++wave_number_;
            }
            break;
    }

    if (mode_ == net::GameMode::ClearTheZone) {
        return out;
    }

    float hp_m = 1.0f, spd_m = 1.0f, dmg_m = 1.0f;
    compute_survival_multipliers(telemetry.elapsed_sec, hp_m, spd_m, dmg_m);

    const int max_commons = max_commons_for(players);
    const int max_specials = max_specials_for(players);
    const float count_scale = preset_.spawn_count_mult * threat_.spawn_mult;

    if (phase_ == net::DirectorPhase::Relax) {
        return out;
    }

    if (phase_ == net::DirectorPhase::Peak && !peak_burst_emitted_) {
        peak_burst_emitted_ = true;
        const int burst = std::max(
            0, std::min(max_commons - telemetry.active_commons,
                        static_cast<int>(std::lround((4 + players * 2) * count_scale))));
        for (int i = 0; i < burst; ++i) {
            const std::string cid = pick_common_id();
            if (!cid.empty()) {
                out.push_back({cid, choose_right_edge(telemetry.squad_x, wave_number_ > 1), true, hp_m, spd_m, dmg_m});
            }
        }
        if (telemetry.active_specials < max_specials) {
            std::string sid;
            if (!guaranteed_witch_spawned_ && !witch_id_.empty() &&
                telemetry.elapsed_sec >= preset_.special_unlock_sec[2]) {
                sid = witch_id_;
                guaranteed_witch_spawned_ = true;
            } else {
                sid = pick_unlocked_special_id(telemetry.elapsed_sec);
            }
            if (!sid.empty()) {
                const bool alerted = (sid != witch_id_);
                out.push_back({sid, choose_right_edge(telemetry.squad_x, wave_number_ > 1), alerted, hp_m, spd_m, dmg_m});
            }
        }
        return out;
    }

    if (spawn_cooldown_ <= 0.0f && telemetry.active_commons < max_commons) {
        const std::string cid = pick_common_id();
        if (!cid.empty()) {
            out.push_back({cid, choose_right_edge(telemetry.squad_x, wave_number_ > 1), true, hp_m, spd_m, dmg_m});
        }
        spawn_cooldown_ = ((phase_ == net::DirectorPhase::Peak) ? 1.8f : 3.2f) * preset_.spawn_cooldown_mult;
    }

    if (special_cooldown_ <= 0.0f && telemetry.active_specials < max_specials) {
        std::string sid;
        if (!guaranteed_witch_spawned_ && !witch_id_.empty() &&
            telemetry.elapsed_sec >= preset_.special_unlock_sec[2]) {
            sid = witch_id_;
            guaranteed_witch_spawned_ = true;
        } else {
            sid = pick_unlocked_special_id(telemetry.elapsed_sec);
        }
        if (!sid.empty()) {
            const bool alerted = (sid != witch_id_);
            out.push_back({sid, choose_right_edge(telemetry.squad_x, wave_number_ > 1), alerted, hp_m, spd_m, dmg_m});
            special_cooldown_ = ((phase_ == net::DirectorPhase::Peak) ? 8.0f : 13.0f) * preset_.special_cooldown_mult;
        }
    }

    return out;
}

} // namespace undying::server
