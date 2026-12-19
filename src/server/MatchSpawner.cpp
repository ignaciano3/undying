#include "MatchSpawner.hpp"

#include <algorithm>
#include <cmath>

namespace undying::server {

namespace {

struct InitialPickup {
    net::NetPickupKind kind;
    float x;
    float y;
};

void plan_initial_enemies(net::GameMode mode, const MapDef& map, std::uint32_t seed, const DifficultyPreset& preset,
                          const ThreatDef& threat, int players, float squad_start_x,
                          const std::vector<const EnemyDef*>& normals,
                          const std::vector<const EnemyDef*>& uncommons, const std::vector<const EnemyDef*>& rares,
                          std::vector<InitialEnemySpawn>& out) {
    const float first_enemy_x = 1050.0f;
    const float usable_span = std::max(600.0f, map.width - first_enemy_x - 220.0f);
    const float count_scale = preset.spawn_count_mult * threat.spawn_mult;

    if (mode == net::GameMode::Survival) {
        const float survival_first_x = std::min(squad_start_x + 850.0f, std::max(64.0f, map.width - 220.0f));
        const float survival_max_x = std::max(64.0f, map.width - 120.0f);
        const std::size_t initial_normals =
            static_cast<std::size_t>(std::max(1L, std::lround((5 + 2 * players) * count_scale)));
        for (std::size_t i = 0; i < initial_normals; ++i) {
            const float x = std::min(survival_first_x + static_cast<float>(i) * 260.0f, survival_max_x);
            const float y = enemy_spawn_y(map, static_cast<float>(((i + seed) * 37) % 100) / 100.0f);
            out.push_back({normals[i % normals.size()]->id, Vec3{x, y, 0.0f}});
        }
        return;
    }

    const int raw_total = ((mode == net::GameMode::Campaign) ? 34 : 30) + 6 * players;
    const std::size_t total_enemies = static_cast<std::size_t>(std::min(80L, std::lround(raw_total * count_scale)));
    const EnemyDef* witch_def = nullptr;
    for (const EnemyDef* r : rares) {
        if (r->behavior_profile == "scream_summoner") {
            witch_def = r;
            break;
        }
    }
    if (!witch_def) {
        for (const EnemyDef* u : uncommons) {
            if (u->behavior_profile == "scream_summoner") {
                witch_def = u;
                break;
            }
        }
    }
    const float intro = preset.special_intro_progress;
    const float tier2 = preset.special_unlock_sec[1] <= 0.0f ? intro : intro + 0.25f * (1.0f - intro);
    const float tier3 = preset.special_unlock_sec[2] <= 0.0f ? intro : intro + 0.50f * (1.0f - intro);
    const std::size_t guaranteed_witch_idx = static_cast<std::size_t>(
        std::lround(preset.witch_intro_progress * static_cast<float>(total_enemies > 0 ? total_enemies - 1 : 0)));
    auto tier_allowed = [&](float progress, std::size_t tier) {
        const float gate = tier == 0 ? intro : (tier == 1 ? tier2 : tier3);
        return progress >= gate;
    };
    bool witch_placed = false;
    std::size_t special_slot = 0;
    std::size_t uncommon_cursor = 0;
    std::size_t rare_cursor = 0;

    for (std::size_t i = 0; i < total_enemies; ++i) {
        const float progress =
            static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1, total_enemies - 1));
        const float x = first_enemy_x + progress * usable_span;
        const float y = enemy_spawn_y(map, static_cast<float>(((i + seed) * 37) % 100) / 100.0f);

        const EnemyDef* chosen = normals[i % normals.size()];
        if (witch_def && !witch_placed && i == guaranteed_witch_idx) {
            chosen = witch_def;
            witch_placed = true;
            if (tier_allowed(progress, 0) && (i % 3 == 2)) {
                ++special_slot;
            }
        } else if ((!uncommons.empty() || !rares.empty()) && tier_allowed(progress, 0) && (i % 3 == 2)) {
            std::vector<const EnemyDef*> eligible_rares;
            if (tier_allowed(progress, 2)) {
                eligible_rares = rares;
            } else if (tier_allowed(progress, 1)) {
                for (const EnemyDef* r : rares) {
                    if (r->director_cost <= 5) {
                        eligible_rares.push_back(r);
                    }
                }
            }

            if (!eligible_rares.empty() && (uncommons.empty() || (special_slot % 4 == 3))) {
                chosen = eligible_rares[rare_cursor++ % eligible_rares.size()];
                if (chosen == witch_def) {
                    witch_placed = true;
                }
            } else if (!uncommons.empty()) {
                chosen = uncommons[uncommon_cursor++ % uncommons.size()];
            }
            ++special_slot;
        }
        out.push_back({chosen->id, Vec3{x, y, 0.0f}});
    }
}

std::vector<InitialPickup> plan_initial_pickups(net::GameMode mode, const MapDef& map, float squad_start_x,
                                                const std::vector<Vec3>& campaign_loot_anchors) {
    const float road_mid = (map.road_y_min + map.road_y_max) * 0.5f;
    std::vector<InitialPickup> out;

    if (mode == net::GameMode::Survival) {
        // Starter arena supplies down the street (delayed so match starts empty of free pickups)
        const float max_x = std::max(180.0f, map.width - 180.0f);
        out.push_back({net::NetPickupKind::AmmoCrate, std::clamp(squad_start_x + 720.0f, 180.0f, max_x),
                       road_mid - 25.0f});
        out.push_back({net::NetPickupKind::Medkit, std::clamp(squad_start_x + 1450.0f, 180.0f, max_x),
                       road_mid + 25.0f});
        out.push_back(
            {net::NetPickupKind::GrenadePack, std::clamp(squad_start_x + 2150.0f, 180.0f, max_x), road_mid});
    } else if (mode == net::GameMode::Campaign) {
        // Safe Room starting supplies + deterministic chunk loot anchors
        out.push_back({net::NetPickupKind::Medkit, 460.0f, road_mid - 20.0f});
        out.push_back({net::NetPickupKind::AmmoCrate, 540.0f, road_mid + 20.0f});
        const net::NetPickupKind cycle[] = {net::NetPickupKind::AmmoCrate, net::NetPickupKind::PainPills,
                                            net::NetPickupKind::GrenadePack, net::NetPickupKind::Medkit};
        for (std::size_t i = 0; i < campaign_loot_anchors.size(); ++i) {
            const auto& pt = campaign_loot_anchors[i];
            if (pt.x > 650.0f) {
                out.push_back({cycle[i % 4], pt.x, pt.y});
            }
        }
    } else {
        out.push_back({net::NetPickupKind::AmmoCrate, 1150.0f, road_mid});
        out.push_back({net::NetPickupKind::GrenadePack, 1950.0f, road_mid + 18.0f});
        out.push_back({net::NetPickupKind::PainPills, 2750.0f, road_mid - 20.0f});
        out.push_back({net::NetPickupKind::AmmoCrate, 3550.0f, road_mid + 15.0f});
        out.push_back({net::NetPickupKind::Medkit, 4300.0f, road_mid - 15.0f});
    }
    return out;
}

void thin_and_guarantee_pickups(net::GameMode mode, const DifficultyPreset& preset, const ThreatDef& threat,
                                std::vector<InitialPickup>& initial_pickups) {
    std::sort(initial_pickups.begin(), initial_pickups.end(),
              [](const InitialPickup& a, const InitialPickup& b) { return a.x < b.x; });
    const float loot_mult = std::clamp(preset.loot_mult * threat.loot_mult, 0.0f, 1.0f);
    const std::size_t candidate_count = initial_pickups.size();
    const std::size_t keep_count = std::min(
        candidate_count,
        static_cast<std::size_t>(std::max(1L, std::lround(static_cast<float>(candidate_count) * loot_mult))));
    if (keep_count >= candidate_count) {
        return;
    }

    std::vector<InitialPickup> kept;
    kept.reserve(keep_count);
    for (std::size_t i = 0; i < keep_count; ++i) {
        const std::size_t idx =
            keep_count == 1
                ? 0
                : static_cast<std::size_t>(std::lround(static_cast<double>(i) * (candidate_count - 1) /
                                                       static_cast<double>(keep_count - 1)));
        kept.push_back(initial_pickups[idx]);
    }

    auto kept_has = [&](net::NetPickupKind kind) {
        return std::any_of(kept.begin(), kept.end(), [&](const InitialPickup& p) { return p.kind == kind; });
    };
    auto find_original = [&](net::NetPickupKind kind) -> const InitialPickup* {
        for (const auto& p : initial_pickups) {
            if (p.kind == kind) return &p;
        }
        return nullptr;
    };
    auto ensure_kind = [&](net::NetPickupKind kind, net::NetPickupKind protected_kind, bool protect) {
        const InitialPickup* src = find_original(kind);
        if (!src || kept_has(kind)) return;
        std::size_t best = kept.size();
        float best_dist = 1e9f;
        for (std::size_t j = 0; j < kept.size(); ++j) {
            if (protect && kept[j].kind == protected_kind) continue;
            const float d = std::abs(kept[j].x - src->x);
            if (d < best_dist) {
                best_dist = d;
                best = j;
            }
        }
        if (best == kept.size()) {
            kept.push_back(*src);
        } else {
            kept[best] = *src;
        }
    };

    ensure_kind(net::NetPickupKind::AmmoCrate, net::NetPickupKind::Medkit, false);
    if (mode == net::GameMode::Campaign) {
        ensure_kind(net::NetPickupKind::Medkit, net::NetPickupKind::AmmoCrate, true);
    }
    std::sort(kept.begin(), kept.end(), [](const InitialPickup& a, const InitialPickup& b) { return a.x < b.x; });
    initial_pickups = std::move(kept);
}

} // namespace

float enemy_spawn_y(const MapDef& map, float unit_frac) noexcept {
    const float road_span = std::max(0.0f, map.road_y_max - map.road_y_min);
    const float top_margin = std::min(14.0f, road_span * 0.10f);
    // Reserve 80px below road_y_max (max spawn Y = 1030 on standard 760..1110 maps) to extend
    // spawns deeper while keeping even crouched Jumpers clearly visible above the bottom viewport
    // edge when the vertical camera pans up toward the far curb (camera_.y = -80px).
    const float bottom_margin = std::min(80.0f, road_span * 0.25f);
    const float y_min = map.road_y_min + top_margin;
    const float y_max = std::max(y_min, map.road_y_max - bottom_margin);
    return y_min + (y_max - y_min) * std::clamp(unit_frac, 0.0f, 1.0f);
}

InitialSpawnPlan build_initial_spawn_plan(net::GameMode mode, const MapDef& map, std::uint32_t seed,
                                          const ContentRegistry& registry, const DifficultyPreset& preset,
                                          const ThreatDef& threat, int player_count,
                                          const std::vector<Vec3>& campaign_loot_anchors,
                                          float initial_pickup_delay_sec, float pickup_stagger_sec,
                                          float squad_start_x) {
    InitialSpawnPlan plan;

    // Partition enemies by category (normal / uncommon / rare), sorting special tiers by cost then id
    std::vector<const EnemyDef*> normals;
    std::vector<const EnemyDef*> uncommons;
    std::vector<const EnemyDef*> rares;
    for (const auto& e : registry.enemies()) {
        switch (e.category) {
            case EnemyCategory::Normal:
                normals.push_back(&e);
                break;
            case EnemyCategory::Uncommon:
                uncommons.push_back(&e);
                break;
            case EnemyCategory::Rare:
                rares.push_back(&e);
                break;
            case EnemyCategory::Boss:
                // Boss enemies are reserved for future boss encounters and excluded from standard initial pools.
                break;
        }
    }
    auto by_cost_then_id = [](const EnemyDef* a, const EnemyDef* b) {
        if (a->director_cost != b->director_cost) {
            return a->director_cost < b->director_cost;
        }
        return a->id < b->id;
    };
    std::sort(uncommons.begin(), uncommons.end(), by_cost_then_id);
    std::sort(rares.begin(), rares.end(), by_cost_then_id);
    if (normals.empty() && !registry.enemies().empty()) {
        normals.push_back(&registry.enemies().front());
    }
    if (normals.empty()) {
        return plan;
    }

    const int players = std::max(1, player_count);
    plan_initial_enemies(mode, map, seed, preset, threat, players, squad_start_x, normals, uncommons, rares,
                         plan.enemies);

    std::vector<InitialPickup> initial_pickups =
        plan_initial_pickups(mode, map, squad_start_x, campaign_loot_anchors);
    thin_and_guarantee_pickups(mode, preset, threat, initial_pickups);

    plan.pending_pickups.reserve(initial_pickups.size());
    for (std::size_t idx = 0; idx < initial_pickups.size(); ++idx) {
        const auto& pk = initial_pickups[idx];
        plan.pending_pickups.push_back(
            {pk.kind, pk.x, pk.y, initial_pickup_delay_sec + static_cast<float>(idx) * pickup_stagger_sec});
    }
    return plan;
}

} // namespace undying::server
