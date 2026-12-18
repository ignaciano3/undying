#pragma once

#include "AIDirector.hpp"
#include "SimTypes.hpp"
#include "ai/EnemyAI.hpp"
#include "ai/SoldierAI.hpp"
#include "content/ContentRegistry.hpp"
#include "math/Vec3.hpp"
#include "net/Protocol.hpp"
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

    /// Replaces the soldier bot AI controller (falls back to `HeuristicSoldierAI` if null).
    void set_soldier_controller(std::unique_ptr<ai::ISoldierController> controller);
    /// Replaces the enemy AI controller (falls back to `HeuristicEnemyAI` if null).
    void set_enemy_controller(std::unique_ptr<ai::IEnemyController> controller);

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
    float ammo_resupply_interval_sec() const noexcept;

private:
    struct PendingInput {
        net::ClientInputMsg latest{};
        std::uint16_t latched_edges = 0;
        float latched_throw_charge = 0.0f;
        bool has_input = false;
    };

    void move_actor_with_collisions(SimActor& actor, float dx, float dy, bool ignore_entities = false);
    void apply_soft_separation(float dt);

    SimWorldView build_world_view() const noexcept;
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
    bool spawn_ammo_resupply();
    void update_campaign_extraction(float dt);

    void apply_soldier_motion(SimActor& actor, float mx, float my, bool sprinting, float dt, float depth_ratio);
    void execute_soldier_intent(SimActor& bot, const ai::SoldierIntent& intent, float dt, float depth_ratio);
    void update_enemy(SimActor& enemy, float dt);
    void execute_enemy_intent(SimActor& enemy, const EnemyDef& edef, const ai::EnemyIntent& intent, float dt);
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
    std::unique_ptr<ai::ISoldierController> soldier_ai_;
    std::unique_ptr<ai::IEnemyController> enemy_ai_;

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
    float ammo_resupply_timer_ = 0.0f;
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
