#pragma once

#include "AIDirector.hpp"
#include "content/ContentRegistry.hpp"
#include "math/Vec3.hpp"
#include "net/Protocol.hpp"
#include "stats/StatBlock.hpp"
#include "world/CampaignGenerator.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace undying::server {

/// Authoritative server-side room managing lobby state and the fixed-timestep
/// 2.5D combat simulation, AI Director, all 5 infected behaviors, downed/revive
/// flow, and ground hazard zones.
class MatchRoom {
public:
    static constexpr float kInitialPickupDelaySec = 20.0f;
    static constexpr float kPickupStaggerSec = 6.0f;

    MatchRoom(std::uint32_t match_id, net::GameMode mode, const MapDef& map, std::uint32_t seed,
              const ContentRegistry& registry, net::Difficulty difficulty = net::Difficulty::Normal);

    std::uint32_t match_id() const noexcept { return match_id_; }
    net::GameMode mode() const noexcept { return mode_; }
    net::Difficulty difficulty() const noexcept { return difficulty_; }
    const MapDef& map() const noexcept { return active_map_; }
    std::uint32_t seed() const noexcept { return seed_; }
    std::uint32_t host_player_id() const noexcept { return host_player_id_; }
    bool started() const noexcept { return started_; }
    bool match_over() const noexcept { return match_over_; }
    bool victory() const noexcept { return victory_; }
    bool paused() const noexcept { return paused_; }
    bool cheats_used() const noexcept { return cheats_used_; }
    bool god_mode_active() const noexcept { return cheat_god_mode_; }
    bool infinite_ammo_active() const noexcept { return cheat_infinite_ammo_; }
    bool result_dispatched() const noexcept { return result_dispatched_; }
    void mark_result_dispatched() noexcept { result_dispatched_ = true; }
    float elapsed_sec() const noexcept { return elapsed_sec_; }
    std::uint32_t kills() const noexcept { return kills_; }
    std::uint32_t bullets_fired() const noexcept { return bullets_fired_; }
    std::string squad_names_csv() const;
    bool empty() const noexcept;
    std::size_t player_count() const noexcept { return lobby_players_.size(); }

    bool add_player(std::uint32_t player_id, std::string name, std::string soldier_id, std::string& error_out);
    bool add_bot(std::uint32_t requester_id, std::string soldier_id, std::string& error_out);
    bool remove_bot(std::uint32_t requester_id, std::uint32_t bot_player_id, std::string& error_out);
    void remove_player(std::uint32_t player_id);
    bool update_player(std::uint32_t player_id, const net::LobbyUpdateReq& req, std::string& error_out);
    bool start_match(std::string& error_out);
    bool set_paused(std::uint32_t player_id, bool paused, std::string& error_out);

    void submit_input(std::uint32_t player_id, const net::ClientInputMsg& input);
    bool apply_cheat(std::uint32_t player_id, const net::CheatCmdReq& cmd, std::string& error_out);
    void tick(float dt);

    net::LobbyStateMsg build_lobby_state() const;
    net::MatchSummary build_summary() const;
    net::WorldSnapshotMsg build_snapshot_for(std::uint32_t player_id) const;
    std::vector<net::CombatEventMsg> drain_combat_events();
    std::vector<std::uint32_t> player_ids() const;

    // Deterministic hooks used by automated unit tests (and future Milestone 5 cheats)
    void clear_enemies_for_test();
    std::uint32_t spawn_enemy_at(std::string_view enemy_id, Vec3 pos, bool facing_right, bool alerted = false,
                                 float hp_mult = 1.0f, float speed_mult = 1.0f, float dmg_mult = 1.0f);
    void set_player_position_for_test(std::uint32_t player_id, Vec3 pos, bool facing_right);
    void damage_player_for_test(std::uint32_t player_id, float amount);
    void spawn_hazard_zone(net::NetHazardKind kind, float x, float y, float rx, float ry, float duration_sec,
                           float dps);
    std::uint32_t spawn_pickup(net::NetPickupKind kind, float x, float y);
    float extraction_trigger_x() const noexcept { return extraction_trigger_x_; }

private:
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
        float patrol_origin_x = 0.0f;
        float bot_think_timer = 0.0f;
        std::uint32_t bot_target_id = 0;
        float nav_detour_y = 0.0f;
        float nav_detour_timer = 0.0f;
        float nav_stuck_timer = 0.0f;
        float flank_y_offset = 0.0f;
        float bot_ability_cooldown = 0.0f;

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

    struct PendingInput {
        net::ClientInputMsg latest{};
        std::uint16_t latched_edges = 0;
        float latched_throw_charge = 0.0f;
        bool has_input = false;
    };

    const ObstaclePlacement* find_blocking_obstacle(const FootprintBox& box) const noexcept;
    bool collides_any_obstacle(const FootprintBox& box) const noexcept;
    Vec3 find_clear_spawn(Vec3 desired, float half_w, float half_d, float height) const noexcept;
    float enemy_spawn_y(float unit_frac) const noexcept;
    void move_actor_with_collisions(SimActor& actor, float dx, float dy, bool ignore_entities = false);
    void compute_ai_steering(SimActor& actor, float dx_target, float dy_target, float speed, float dt,
                             float depth_ratio, float& out_mx, float& out_my) const noexcept;
    void apply_soft_separation(float dt);

    const WeaponDef* active_weapon_for(const SimActor& soldier) const noexcept;
    SimActor* find_actor_by_id(std::uint32_t entity_id) noexcept;
    SimActor* find_nearest_soldier(const SimActor& from, bool upright_only = false) noexcept;
    int count_upright_soldiers() const noexcept;
    void release_pin_from_jumper(SimActor& jumper);
    void release_pin_on_soldier(SimActor& soldier);
    void apply_damage_to_soldier(SimActor& soldier, float amount);
    void apply_damage_to_enemy(SimActor& enemy, float amount, float knockback_x, float knockback_z,
                               bool from_right_side, bool pierces_guard, bool explosive);

    void spawn_initial_entities();
    void spawn_from_director(const std::vector<SpawnRequest>& reqs);
    DirectorTelemetry collect_telemetry() const noexcept;
    float player_hp_mult() const noexcept;

    void handle_soldier_shoot(SimActor& soldier);
    void handle_soldier_reload(SimActor& soldier);
    void handle_soldier_shove(SimActor& soldier);
    void handle_soldier_throw(SimActor& soldier, float charge_ratio);
    void handle_soldier_switch_weapon(SimActor& soldier);
    void handle_soldier_cycle_grenade(SimActor& soldier);
    void handle_soldier_heal_self(SimActor& soldier);
    void handle_soldier_interact(SimActor& soldier, float dt);
    void spawn_survival_supply_drop();
    void update_campaign_extraction(float dt);

    void apply_soldier_motion(SimActor& actor, float mx, float my, bool sprinting, float dt, float depth_ratio);
    void update_bot_ai(SimActor& bot, float dt, float depth_ratio);
    bool try_bot_use_ability(SimActor& bot, SimActor* primary_target);
    bool try_bot_smoke_for_revive(SimActor& bot, const SimActor& downed_ally);
    float pick_offlane_y(float target_y, float preferred_offset) const noexcept;
    void update_enemy_ai(SimActor& enemy, float dt);
    void update_hazards(float dt);
    void cleanup_expired_corpses(float dt);
    void detonate_projectile(const SimProjectile& proj);
    void check_match_end();

    std::uint32_t match_id_ = 0;
    net::GameMode mode_ = net::GameMode::ClearTheZone;
    const MapDef& base_map_;
    MapDef active_map_{};
    std::uint32_t seed_ = 0;
    const ContentRegistry& registry_;
    net::Difficulty difficulty_ = net::Difficulty::Normal;
    DifficultyPreset preset_{};
    ThreatDef threat_{};
    std::unique_ptr<AIDirector> director_;

    std::uint32_t host_player_id_ = 0;
    std::uint32_t next_bot_seq_ = 0;
    bool started_ = false;
    bool match_over_ = false;
    bool victory_ = false;
    bool paused_ = false;
    std::uint32_t paused_by_ = 0;
    bool result_dispatched_ = false;
    bool cheat_god_mode_ = false;
    bool cheat_infinite_ammo_ = false;
    bool cheats_used_ = false;
    std::uint32_t server_tick_ = 0;
    float elapsed_sec_ = 0.0f;
    std::uint32_t kills_ = 0;
    std::uint32_t bullets_fired_ = 0;
    std::uint32_t next_entity_id_ = 1;
    std::uint32_t next_proj_id_ = 1;
    std::uint32_t next_zone_id_ = 1;
    std::uint32_t next_pickup_id_ = 1;

    // Campaign & Survival progression state
    std::vector<Vec3> campaign_loot_anchors_;
    float extraction_trigger_x_ = 0.0f;
    bool extraction_active_ = false;
    float extraction_timer_ = 0.0f;
    net::DirectorPhase prev_director_phase_ = net::DirectorPhase::BuildUp;

    std::vector<net::LobbyPlayerInfo> lobby_players_;
    std::unordered_map<std::uint32_t, PendingInput> inputs_;
    std::vector<SimActor> actors_;
    std::vector<SimProjectile> projectiles_;
    std::vector<SimHazardZone> hazards_;
    std::vector<SimPickup> pickups_;
    std::vector<PendingPickup> pending_pickups_;
    std::vector<net::CombatEventMsg> pending_events_;
    std::vector<SpawnRequest> deferred_spawns_;
};

} // namespace undying::server
