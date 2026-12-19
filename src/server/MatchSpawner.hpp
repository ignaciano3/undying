#pragma once

#include "SimTypes.hpp"
#include "content/ContentRegistry.hpp"
#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"
#include "net/Protocol.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace undying::server {

struct InitialEnemySpawn {
    std::string enemy_id;
    Vec3 pos{};
};

struct InitialSpawnPlan {
    std::vector<InitialEnemySpawn> enemies;
    std::vector<PendingPickup> pending_pickups;
};

/// Computes a Y coordinate within the walkable road band while keeping bottom-edge clearance.
float enemy_spawn_y(const MapDef& map, float unit_frac) noexcept;

/// Deterministically plans initial enemy placements and staggered pickup drops for a match.
InitialSpawnPlan build_initial_spawn_plan(net::GameMode mode, const MapDef& map, std::uint32_t seed,
                                          const ContentRegistry& registry, const DifficultyPreset& preset,
                                          const ThreatDef& threat, int player_count,
                                          const std::vector<Vec3>& campaign_loot_anchors,
                                          float initial_pickup_delay_sec, float pickup_stagger_sec,
                                          float squad_start_x = 200.0f);

} // namespace undying::server
