#pragma once

#include "content/ContentRegistry.hpp"
#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"
#include "net/Protocol.hpp"
#include "stats/StatBlock.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace undying::server {

inline constexpr float kGravityZ = 980.0f;

/// Looks up a numeric behavior parameter from an enemy definition, falling back to `fallback`.
inline float enemy_param(const EnemyDef& def, const char* key, float fallback) noexcept {
    if (auto it = def.params.find(key); it != def.params.end()) {
        return it->second;
    }
    return fallback;
}

/// Returns the configured projectile definition for `kind`, or a safe default if missing.
inline const ProjectileDef& projectile_def_for(const ContentRegistry& registry, net::NetProjectileKind kind) noexcept {
    static const ProjectileDef kFallback{};
    if (const auto* def = registry.find_projectile(net::net_projectile_id(kind))) {
        return *def;
    }
    return kFallback;
}

/// Per-actor mutable AI and navigation state owned by `SimActor` and updated by AI controllers.
struct ActorAIState {
    float patrol_origin_x = 0.0f;
    float bot_think_timer = 0.0f;
    std::uint32_t bot_target_id = 0;
    float nav_detour_y = 0.0f;
    float nav_detour_timer = 0.0f;
    float nav_stuck_timer = 0.0f;
    float flank_y_offset = 0.0f;
    float bot_ability_cooldown = 0.0f;
};

struct SimActor {
    std::uint32_t entity_id = 0;
    std::uint32_t owner_player_id = 0; // 0 for enemies
    net::NetEntityKind kind = net::NetEntityKind::Soldier;
    ContentId content_id = 0;
    std::string def_id;

    Vec3 pos{};
    Vec3 vel{};
    float half_w = 20.0f;
    float half_d = 12.0f;
    float height = 96.0f;
    bool facing_right = true;

    StatBlock stats;
    float health = 100.0f;
    float max_health = 100.0f;
    float temp_health = 0.0f;

    // Soldier weapon, consumable & grenade inventory
    int primary_mag = 0;
    int primary_reserve = 0;
    int sidearm_mag = 15;
    bool using_sidearm = false;
    net::NetConsumableKind consumable = net::NetConsumableKind::None;
    int frag_grenades = 0;
    int smoke_grenades = 0;
    bool selected_smoke = false;

    // Downed / revive / pin / status state
    bool downed = false;
    bool alive = true;
    bool is_bot = false;
    int downs_count = 0;
    float bleedout_timer = 0.0f;
    float revive_progress = 0.0f;
    bool being_revived_this_tick = false;
    std::uint32_t pinned_by_entity_id = 0;   // On soldier: Jumper entity pinning them
    std::uint32_t pinning_target_id = 0;     // On Jumper: soldier entity being pinned
    float smoke_stun_timer = 0.0f;

    // AI & action state
    net::NetAnimState anim = net::NetAnimState::Idle;
    float action_lock_timer = 0.0f;
    float fire_cooldown = 0.0f;
    float shove_cooldown = 0.0f;
    float skill_cooldown = 0.0f;
    float hit_flash = 0.0f;
    float corpse_timer = 0.0f;

    bool alerted = false;
    bool guarding = false;          // Spear frontal Protect stance
    bool leaping = false;           // Jumper airborne leap
    float attack_cooldown = 0.0f;
    float special_cooldown = 0.0f;
    float telegraph_timer = 0.0f;
    float charge_timer = 0.0f;
    float speed_mult = 1.0f;
    float damage_mult = 1.0f;
    ActorAIState ai{};

    FootprintBox footprint() const noexcept { return FootprintBox{pos, half_w, half_d, height}; }
};

struct SimProjectile {
    std::uint32_t proj_id = 0;
    net::NetProjectileKind kind = net::NetProjectileKind::FragGrenade;
    Vec3 pos{};
    Vec3 vel{};
    float blast_rx = 220.0f;
    float blast_ry = 95.0f;
    float damage = 65.0f;
    float hazard_duration = 0.0f;
    float hazard_dps = 0.0f;
};

struct SimHazardZone {
    std::uint32_t zone_id = 0;
    net::NetHazardKind kind = net::NetHazardKind::SmokeCloud;
    float x = 0.0f;
    float y = 0.0f;
    float radius_x = 120.0f;
    float radius_y = 50.0f;
    float remaining_sec = 0.0f;
    float dps = 0.0f;
};

struct SimPickup {
    std::uint32_t pickup_id = 0;
    net::NetPickupKind kind = net::NetPickupKind::AmmoCrate;
    float x = 0.0f;
    float y = 0.0f;
};

struct PendingPickup {
    net::NetPickupKind kind = net::NetPickupKind::AmmoCrate;
    float x = 0.0f;
    float y = 0.0f;
    float spawn_at_sec = 0.0f;
};

/// Read-only snapshot of room state passed to AI controllers during decision making.
struct SimWorldView {
    const MapDef& map;
    const ContentRegistry& registry;
    const std::vector<SimActor>& actors;
    const std::vector<SimHazardZone>& hazards;
    const std::vector<SimPickup>& pickups;
    std::uint32_t host_player_id = 0;

    /// Finds an actor by entity ID, or returns nullptr if not present.
    const SimActor* find_actor_by_id(std::uint32_t entity_id) const noexcept {
        for (const auto& a : actors) {
            if (a.entity_id == entity_id) {
                return &a;
            }
        }
        return nullptr;
    }

    /// Finds the nearest living soldier to `from` using 2.5D depth-weighted distance.
    const SimActor* find_nearest_soldier(const SimActor& from, bool upright_only = false) const noexcept {
        const SimActor* best = nullptr;
        float best_dist_sq = 1e18f;
        for (const auto& a : actors) {
            if (a.kind != net::NetEntityKind::Soldier || !a.alive) continue;
            if (upright_only && a.downed) continue;
            const float dx = a.pos.x - from.pos.x;
            const float dy = (a.pos.y - from.pos.y) * 2.0f;
            const float d2 = dx * dx + dy * dy;
            if (d2 < best_dist_sq) {
                best_dist_sq = d2;
                best = &a;
            }
        }
        return best;
    }

    /// Returns the currently equipped weapon definition for `soldier`, or nullptr if unknown.
    const WeaponDef* active_weapon_for(const SimActor& soldier) const noexcept {
        const SoldierDef* sdef = registry.find_soldier(soldier.def_id);
        if (!sdef) return nullptr;
        return registry.find_weapon(soldier.using_sidearm ? sdef->sidearm_weapon_id : sdef->primary_weapon_id);
    }
};

} // namespace undying::server
