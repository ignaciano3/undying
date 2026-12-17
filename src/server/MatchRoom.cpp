#include "MatchRoom.hpp"

#include <algorithm>
#include <cmath>

namespace undying::server {

namespace {

constexpr float kGravityZ = 980.0f;
constexpr std::size_t kMaxPlayersPerMatch = 4;

float enemy_param(const EnemyDef& def, const char* key, float fallback) noexcept {
    if (auto it = def.params.find(key); it != def.params.end()) {
        return it->second;
    }
    return fallback;
}

float estimate_grenade_distance(float charge_ratio) noexcept {
    const float c = std::clamp(charge_ratio, 0.0f, 1.0f);
    const float vx = 240.0f + c * 460.0f;
    const float vz = 360.0f + c * 220.0f;
    const float t = (vz + std::sqrt(vz * vz + 2.0f * kGravityZ * 68.0f)) / kGravityZ;
    return 24.0f + vx * t;
}

float solve_grenade_charge_for_distance(float target_abs_dx) noexcept {
    float lo = 0.0f;
    float hi = 1.0f;
    for (int i = 0; i < 8; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (estimate_grenade_distance(mid) < target_abs_dx) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return 0.5f * (lo + hi);
}

} // namespace

MatchRoom::MatchRoom(std::uint32_t match_id, net::GameMode mode, const MapDef& map, std::uint32_t seed,
                     const ContentRegistry& registry, net::Difficulty difficulty)
    : match_id_(match_id), mode_(mode), base_map_(map), active_map_(map), seed_(seed), registry_(registry),
      difficulty_(difficulty), preset_(registry.difficulty_preset(static_cast<std::size_t>(difficulty))),
      threat_(map.threat) {}

std::string MatchRoom::squad_names_csv() const {
    std::string out;
    for (std::size_t i = 0; i < lobby_players_.size(); ++i) {
        if (i > 0) out += ", ";
        out += lobby_players_[i].name;
    }
    return out.empty() ? "Solo" : out;
}

bool MatchRoom::empty() const noexcept {
    return std::none_of(lobby_players_.begin(), lobby_players_.end(),
                        [](const auto& p) { return !p.is_bot; });
}

bool MatchRoom::add_player(std::uint32_t player_id, std::string name, std::string soldier_id, std::string& error_out) {
    if (started_) {
        error_out = "Match has already started.";
        return false;
    }
    if (lobby_players_.size() >= kMaxPlayersPerMatch) {
        error_out = "Match is full (max 4 players).";
        return false;
    }
    if (!registry_.find_soldier(soldier_id)) {
        if (registry_.soldiers().empty()) {
            error_out = "Server has no registered soldiers.";
            return false;
        }
        soldier_id = registry_.soldiers().front().id;
    }

    for (const auto& p : lobby_players_) {
        if (p.player_id == player_id) {
            return true;
        }
    }

    if (host_player_id_ == 0) {
        host_player_id_ = player_id;
    }

    lobby_players_.push_back({player_id, std::move(name), std::move(soldier_id), false, false});
    inputs_[player_id] = PendingInput{};
    return true;
}

bool MatchRoom::add_bot(std::uint32_t requester_id, std::string soldier_id, std::string& error_out) {
    if (started_) {
        error_out = "Cannot add AI teammates after the match has started.";
        return false;
    }
    if (requester_id != host_player_id_) {
        error_out = "Only the match host can add AI teammates.";
        return false;
    }
    if (lobby_players_.size() >= kMaxPlayersPerMatch) {
        error_out = "Match is full (max 4 players).";
        return false;
    }
    const SoldierDef* sdef = registry_.find_soldier(soldier_id);
    if (!sdef) {
        error_out = "Unknown soldier class: " + soldier_id;
        return false;
    }

    const std::uint32_t bot_id = net::kBotPlayerIdBase + next_bot_seq_++;
    const std::string base_name = "AI " + sdef->display_name;
    std::string bot_name = base_name;
    int suffix = 2;
    while (std::any_of(lobby_players_.begin(), lobby_players_.end(),
                       [&](const auto& p) { return p.name == bot_name; })) {
        bot_name = base_name + " " + std::to_string(suffix++);
    }

    lobby_players_.push_back({bot_id, std::move(bot_name), std::move(soldier_id), true, true});
    return true;
}

bool MatchRoom::remove_bot(std::uint32_t requester_id, std::uint32_t bot_player_id, std::string& error_out) {
    if (started_) {
        error_out = "Cannot remove AI teammates after the match has started.";
        return false;
    }
    if (requester_id != host_player_id_) {
        error_out = "Only the match host can remove AI teammates.";
        return false;
    }
    auto it = std::find_if(lobby_players_.begin(), lobby_players_.end(),
                           [bot_player_id](const auto& p) { return p.player_id == bot_player_id && p.is_bot; });
    if (it == lobby_players_.end()) {
        error_out = "AI teammate not found.";
        return false;
    }
    lobby_players_.erase(it);
    return true;
}

void MatchRoom::remove_player(std::uint32_t player_id) {
    for (auto& a : actors_) {
        if (a.owner_player_id == player_id) {
            release_pin_on_soldier(a);
        }
    }
    std::erase_if(lobby_players_, [player_id](const auto& p) { return p.player_id == player_id; });
    inputs_.erase(player_id);
    std::erase_if(actors_, [player_id](const auto& a) { return a.owner_player_id == player_id; });

    if (paused_by_ == player_id) {
        paused_ = false;
        paused_by_ = 0;
        for (auto& [_, inp] : inputs_) {
            inp.latched_edges = 0;
            inp.latched_throw_charge = 0.0f;
            inp.latest.flags = 0;
            inp.latest.move_x = 0.0f;
            inp.latest.move_y = 0.0f;
        }
    }

    if (empty()) {
        host_player_id_ = 0;
        lobby_players_.clear();
        actors_.clear();
    } else if (host_player_id_ == player_id) {
        for (const auto& p : lobby_players_) {
            if (!p.is_bot) {
                host_player_id_ = p.player_id;
                break;
            }
        }
    }
}

bool MatchRoom::update_player(std::uint32_t player_id, const net::LobbyUpdateReq& req, std::string& error_out) {
    auto it = std::find_if(lobby_players_.begin(), lobby_players_.end(),
                           [player_id](const auto& p) { return p.player_id == player_id; });
    if (it == lobby_players_.end()) {
        error_out = "Player is not in this lobby.";
        return false;
    }

    if (!started_) {
        if (!req.soldier_id.empty()) {
            if (!registry_.find_soldier(req.soldier_id)) {
                error_out = "Unknown soldier class: " + req.soldier_id;
                return false;
            }
            it->soldier_id = req.soldier_id;
        }
        it->ready = req.ready;

        if (req.request_start) {
            if (player_id != host_player_id_) {
                error_out = "Only the match host can start the match.";
                return false;
            }
            for (const auto& p : lobby_players_) {
                if (!p.ready) {
                    error_out = "All players must be READY before starting the match.";
                    return false;
                }
            }
            return start_match(error_out);
        }
    }
    return true;
}

bool MatchRoom::start_match(std::string& error_out) {
    if (started_) {
        return true;
    }
    if (lobby_players_.empty()) {
        error_out = "Cannot start an empty match.";
        return false;
    }

    started_ = true;
    match_over_ = false;
    victory_ = false;
    paused_ = false;
    paused_by_ = 0;
    result_dispatched_ = false;
    cheat_god_mode_ = false;
    cheat_infinite_ammo_ = false;
    cheats_used_ = false;
    server_tick_ = 0;
    elapsed_sec_ = 0.0f;
    kills_ = 0;
    bullets_fired_ = 0;
    actors_.clear();
    projectiles_.clear();
    hazards_.clear();
    pickups_.clear();
    pending_pickups_.clear();
    pending_events_.clear();
    deferred_spawns_.clear();
    campaign_loot_anchors_.clear();
    extraction_active_ = false;
    extraction_timer_ = 0.0f;
    extraction_trigger_x_ = 0.0f;
    prev_director_phase_ = net::DirectorPhase::BuildUp;

    if (mode_ == net::GameMode::Campaign) {
        const auto gen = CampaignGenerator::generate(registry_, base_map_, seed_, kDefaultCampaignMiddleChunks);
        active_map_ = gen.stitched_map;
        campaign_loot_anchors_ = gen.loot_anchors;
        extraction_trigger_x_ = gen.extraction_trigger_x;
        extraction_timer_ = gen.extraction_holdout_sec;
    } else {
        active_map_ = base_map_;
    }

    director_ = std::make_unique<AIDirector>(mode_, seed_, registry_, difficulty_, active_map_.threat);

    spawn_initial_entities();
    return true;
}

bool MatchRoom::set_paused(std::uint32_t player_id, bool paused, std::string& error_out) {
    if (!started_ || match_over_) {
        error_out = "Match can only be paused while in progress.";
        return false;
    }
    const bool is_human = std::any_of(lobby_players_.begin(), lobby_players_.end(),
                                      [player_id](const auto& p) { return !p.is_bot && p.player_id == player_id; });
    if (!is_human) {
        error_out = "Only human players in this match can pause or resume.";
        return false;
    }

    if (paused) {
        paused_ = true;
        paused_by_ = player_id;
    } else {
        paused_ = false;
        paused_by_ = 0;
        for (auto& [_, inp] : inputs_) {
            inp.latched_edges = 0;
            inp.latched_throw_charge = 0.0f;
            inp.latest.flags = 0;
            inp.latest.move_x = 0.0f;
            inp.latest.move_y = 0.0f;
        }
    }
    return true;
}

const ObstaclePlacement* MatchRoom::find_blocking_obstacle(const FootprintBox& box) const noexcept {
    for (const auto& obs : active_map_.obstacles) {
        const FootprintBox obs_box{
            Vec3{obs.x, obs.y, 0.0f}, obs.half_w, obs.half_d, obs.blocks_bullets ? 72.0f : 12.0f};
        if (box.collides_with(obs_box)) {
            return &obs;
        }
    }
    return nullptr;
}

bool MatchRoom::collides_any_obstacle(const FootprintBox& box) const noexcept {
    return find_blocking_obstacle(box) != nullptr;
}

Vec3 MatchRoom::find_clear_spawn(Vec3 desired, float half_w, float half_d, float height) const noexcept {
    const float min_x = 64.0f;
    const float max_x = std::max(min_x, active_map_.width - 64.0f);
    desired.x = std::clamp(desired.x, min_x, max_x);
    desired.y = std::clamp(desired.y, active_map_.road_y_min, active_map_.road_y_max);

    if (!collides_any_obstacle(FootprintBox{desired, half_w + 8.0f, half_d + 6.0f, height})) {
        return desired;
    }

    const bool prefer_up = desired.y > (active_map_.road_y_min + active_map_.road_y_max) * 0.5f;
    for (int step = 1; step <= 16; ++step) {
        const float dx = static_cast<float>(step) * 32.0f;
        const float dy = static_cast<float>(step) * 18.0f;
        const float first_dy = prefer_up ? -dy : dy;
        const float second_dy = -first_dy;
        const Vec3 candidates[] = {
            {desired.x, std::clamp(desired.y + first_dy, active_map_.road_y_min, active_map_.road_y_max), desired.z},
            {desired.x, std::clamp(desired.y + second_dy, active_map_.road_y_min, active_map_.road_y_max), desired.z},
            {std::clamp(desired.x - dx, min_x, max_x), desired.y, desired.z},
            {std::clamp(desired.x + dx, min_x, max_x), desired.y, desired.z},
            {std::clamp(desired.x - dx, min_x, max_x),
             std::clamp(desired.y + first_dy, active_map_.road_y_min, active_map_.road_y_max), desired.z},
            {std::clamp(desired.x + dx, min_x, max_x),
             std::clamp(desired.y + second_dy, active_map_.road_y_min, active_map_.road_y_max), desired.z},
        };
        for (const Vec3& c : candidates) {
            if (!collides_any_obstacle(FootprintBox{c, half_w + 8.0f, half_d + 6.0f, height})) {
                return c;
            }
        }
    }
    return desired;
}

float MatchRoom::enemy_spawn_y(float unit_frac) const noexcept {
    const float road_span = std::max(0.0f, active_map_.road_y_max - active_map_.road_y_min);
    const float top_margin = std::min(14.0f, road_span * 0.10f);
    // Reserve bottom clearance so spawned zombies stay fully visible even when the vertical
    // camera pans up toward the far curb (camera_.y = -80px).
    const float bottom_margin = std::min(72.0f, road_span * 0.25f);
    const float y_min = active_map_.road_y_min + top_margin;
    const float y_max = std::max(y_min, active_map_.road_y_max - bottom_margin);
    return y_min + (y_max - y_min) * std::clamp(unit_frac, 0.0f, 1.0f);
}

void MatchRoom::clear_enemies_for_test() {
    for (auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier) {
            a.pinned_by_entity_id = 0;
        }
    }
    std::erase_if(actors_, [](const auto& a) { return a.kind == net::NetEntityKind::Enemy; });
}

std::uint32_t MatchRoom::spawn_enemy_at(std::string_view enemy_id, Vec3 pos, bool facing_right, bool alerted,
                                        float hp_mult, float speed_mult, float dmg_mult) {
    const EnemyDef* edef = registry_.find_enemy(enemy_id);
    if (!edef) {
        return 0;
    }
    SimActor enemy;
    enemy.entity_id = next_entity_id_++;
    enemy.owner_player_id = 0;
    enemy.kind = net::NetEntityKind::Enemy;
    enemy.content_id = edef->runtime_id;
    enemy.def_id = edef->id;
    enemy.pos = find_clear_spawn(pos, edef->footprint_half_w, edef->footprint_half_d, edef->height);
    enemy.patrol_origin_x = enemy.pos.x;
    enemy.half_w = edef->footprint_half_w;
    enemy.half_d = edef->footprint_half_d;
    enemy.height = edef->height;
    enemy.facing_right = facing_right;
    enemy.max_health = edef->max_health * hp_mult * preset_.hp_mult * player_hp_mult();
    enemy.health = enemy.max_health;
    enemy.speed_mult = speed_mult * preset_.speed_mult;
    enemy.damage_mult = dmg_mult * preset_.damage_mult;
    enemy.alerted = alerted;
    enemy.special_cooldown = (edef->behavior_profile == "leap_pinner") ? 0.35f : 1.5f;

    const std::uint32_t h = enemy.entity_id * 2654435761u ^ seed_;
    const float sign = ((enemy.entity_id % 2u) == 0u) ? 1.0f : -1.0f;
    const float frac = static_cast<float>((h >> 8) % 100u) / 100.0f;
    if (edef->behavior_profile == "leap_pinner") {
        enemy.flank_y_offset = sign * (62.0f + 26.0f * frac);
    } else if (edef->behavior_profile == "corrosive_spitter") {
        enemy.flank_y_offset = sign * (58.0f + 28.0f * frac);
    } else if (edef->behavior_profile == "scream_summoner") {
        enemy.flank_y_offset = sign * (56.0f + 28.0f * frac);
    } else if (edef->behavior_profile == "frontal_guard_charger") {
        enemy.flank_y_offset = sign * (18.0f + 16.0f * frac);
    } else {
        constexpr float kCommonSlots[5] = {-62.0f, 58.0f, -34.0f, 36.0f, 0.0f};
        enemy.flank_y_offset = kCommonSlots[enemy.entity_id % 5u] + (frac - 0.5f) * 14.0f;
    }

    const std::uint32_t id = enemy.entity_id;
    actors_.push_back(std::move(enemy));
    return id;
}

void MatchRoom::set_player_position_for_test(std::uint32_t player_id, Vec3 pos, bool facing_right) {
    for (auto& a : actors_) {
        if (a.owner_player_id == player_id) {
            a.pos = pos;
            a.facing_right = facing_right;
            return;
        }
    }
}

void MatchRoom::damage_player_for_test(std::uint32_t player_id, float amount) {
    for (auto& a : actors_) {
        if (a.owner_player_id == player_id) {
            apply_damage_to_soldier(a, amount);
            check_match_end();
            return;
        }
    }
}

void MatchRoom::spawn_hazard_zone(net::NetHazardKind kind, float x, float y, float rx, float ry, float duration_sec,
                                  float dps) {
    hazards_.push_back({next_zone_id_++, kind, x, y, rx, ry, duration_sec, dps});
}

std::uint32_t MatchRoom::spawn_pickup(net::NetPickupKind kind, float x, float y) {
    const Vec3 clear = find_clear_spawn({x, y, 0.0f}, 24.0f, 14.0f, 36.0f);
    const std::uint32_t id = next_pickup_id_++;
    pickups_.push_back({id, kind, clear.x, clear.y});
    return id;
}

void MatchRoom::spawn_initial_entities() {
    const float road_mid = (active_map_.road_y_min + active_map_.road_y_max) * 0.5f;

    // Spawn squad cleanly near the left side of the map facing right (safe start zone, no enemies on left)
    for (std::size_t i = 0; i < lobby_players_.size(); ++i) {
        const auto& lp = lobby_players_[i];
        const SoldierDef* sdef = registry_.find_soldier(lp.soldier_id);
        if (!sdef) continue;
        const WeaponDef* primary = registry_.find_weapon(sdef->primary_weapon_id);
        const WeaponDef* sidearm = registry_.find_weapon(sdef->sidearm_weapon_id);

        SimActor actor;
        actor.entity_id = next_entity_id_++;
        actor.owner_player_id = lp.player_id;
        actor.is_bot = lp.is_bot;
        actor.kind = net::NetEntityKind::Soldier;
        actor.content_id = sdef->runtime_id;
        actor.def_id = sdef->id;

        const Vec3 desired{200.0f + static_cast<float>(i) * 68.0f,
                           road_mid + (static_cast<float>(i) - 1.0f) * 28.0f, 0.0f};
        actor.pos = find_clear_spawn(desired, sdef->footprint_half_w, sdef->footprint_half_d, sdef->height);
        actor.half_w = sdef->footprint_half_w;
        actor.half_d = sdef->footprint_half_d;
        actor.height = sdef->height;
        actor.facing_right = true;

        actor.stats.set_base(StatId::MaxHealth, sdef->max_health);
        actor.stats.set_base(StatId::WalkSpeed, sdef->walk_speed);
        actor.stats.set_base(StatId::SprintSpeed, sdef->sprint_speed);
        actor.max_health = actor.stats.evaluate(StatId::MaxHealth);
        actor.health = actor.max_health;

        if (primary) {
            actor.primary_mag = primary->magazine_capacity;
            actor.primary_reserve = primary->max_reserve_ammo;
        }
        if (sidearm) {
            actor.sidearm_mag = sidearm->magazine_capacity;
        }
        actor.frag_grenades = sdef->starting_frag_grenades;
        actor.smoke_grenades = sdef->starting_smoke_grenades;
        actor.selected_smoke = (actor.frag_grenades == 0 && actor.smoke_grenades > 0);
        actor.bot_ability_cooldown = actor.is_bot ? (2.0f + static_cast<float>(i) * 1.5f) : 0.0f;
        actors_.push_back(std::move(actor));
    }

    // Separate common infected vs special infected sorted by director_cost
    std::vector<const EnemyDef*> commons;
    std::vector<const EnemyDef*> specials;
    for (const auto& e : registry_.enemies()) {
        if (e.is_special) {
            specials.push_back(&e);
        } else {
            commons.push_back(&e);
        }
    }
    std::sort(specials.begin(), specials.end(),
              [](const EnemyDef* a, const EnemyDef* b) { return a->director_cost < b->director_cost; });
    if (commons.empty() && !registry_.enemies().empty()) {
        commons.push_back(&registry_.enemies().front());
    }
    if (commons.empty()) return;

    // Never spawn enemies to the left of the squad; start with ONLY common zombies ahead on the right,
    // and introduce tougher special infected progressively further to the right (or via AIDirector in Survival).
    const float first_enemy_x = 1050.0f;
    const float usable_span = std::max(600.0f, active_map_.width - first_enemy_x - 220.0f);

    struct InitialPickup {
        net::NetPickupKind kind;
        float x;
        float y;
    };
    std::vector<InitialPickup> initial_pickups;

    const float count_scale = preset_.spawn_count_mult * threat_.spawn_mult;
    const int players = std::max(1, static_cast<int>(lobby_players_.size()));

    if (mode_ == net::GameMode::Survival) {
        const std::size_t initial_commons =
            static_cast<std::size_t>(std::max(1L, std::lround((5 + 2 * players) * count_scale)));
        for (std::size_t i = 0; i < initial_commons; ++i) {
            const float x = first_enemy_x + static_cast<float>(i) * 260.0f;
            const float y = enemy_spawn_y(static_cast<float>(((i + seed_) * 37) % 100) / 100.0f);
            spawn_enemy_at(commons[i % commons.size()]->id, {x, y, 0.0f}, false, false);
        }
        // Starter arena supplies down the street (delayed so match starts empty of free pickups)
        initial_pickups.push_back({net::NetPickupKind::AmmoCrate, 920.0f, road_mid - 25.0f});
        initial_pickups.push_back({net::NetPickupKind::Medkit, 1650.0f, road_mid + 25.0f});
        initial_pickups.push_back({net::NetPickupKind::GrenadePack, 2350.0f, road_mid});
    } else {
        const int raw_total = ((mode_ == net::GameMode::Campaign) ? 34 : 30) + 6 * players;
        const std::size_t total_enemies =
            static_cast<std::size_t>(std::min(80L, std::lround(raw_total * count_scale)));
        const EnemyDef* witch_def = nullptr;
        for (const EnemyDef* s : specials) {
            if (s->behavior_profile == "scream_summoner") {
                witch_def = s;
                break;
            }
        }
        const float intro = preset_.special_intro_progress;
        const float tier2 = preset_.special_unlock_sec[1] <= 0.0f ? intro : intro + 0.25f * (1.0f - intro);
        const float tier3 = preset_.special_unlock_sec[2] <= 0.0f ? intro : intro + 0.50f * (1.0f - intro);
        const std::size_t guaranteed_witch_idx = static_cast<std::size_t>(std::lround(
            preset_.witch_intro_progress * static_cast<float>(total_enemies > 0 ? total_enemies - 1 : 0)));
        auto tier_allowed = [&](float progress, std::size_t tier) {
            const float gate = tier == 0 ? intro : (tier == 1 ? tier2 : tier3);
            return progress >= gate;
        };
        bool witch_placed = false;

        for (std::size_t i = 0; i < total_enemies; ++i) {
            const float progress =
                static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1, total_enemies - 1));
            const float x = first_enemy_x + progress * usable_span;
            const float y = enemy_spawn_y(static_cast<float>(((i + seed_) * 37) % 100) / 100.0f);

            const EnemyDef* chosen = commons[i % commons.size()];
            if (witch_def && !witch_placed && i == guaranteed_witch_idx) {
                chosen = witch_def;
                witch_placed = true;
            } else if (!specials.empty() && tier_allowed(progress, 0) && (i % 3 == 2)) {
                std::size_t max_idx = specials.size();
                if (!tier_allowed(progress, 1)) {
                    max_idx = std::min<std::size_t>(1, specials.size());
                } else if (!tier_allowed(progress, 2)) {
                    max_idx = std::min<std::size_t>(3, specials.size());
                }
                chosen = specials[(i / 3) % max_idx];
                if (chosen == witch_def) {
                    witch_placed = true;
                }
            }
            spawn_enemy_at(chosen->id, {x, y, 0.0f}, false, false);
        }

        if (mode_ == net::GameMode::Campaign) {
            // Safe Room starting supplies + deterministic chunk loot anchors
            initial_pickups.push_back({net::NetPickupKind::Medkit, 460.0f, road_mid - 20.0f});
            initial_pickups.push_back({net::NetPickupKind::AmmoCrate, 540.0f, road_mid + 20.0f});
            const net::NetPickupKind cycle[] = {net::NetPickupKind::AmmoCrate, net::NetPickupKind::PainPills,
                                                net::NetPickupKind::GrenadePack, net::NetPickupKind::Medkit};
            for (std::size_t i = 0; i < campaign_loot_anchors_.size(); ++i) {
                const auto& pt = campaign_loot_anchors_[i];
                if (pt.x > 650.0f) {
                    initial_pickups.push_back({cycle[i % 4], pt.x, pt.y});
                }
            }
        } else {
            initial_pickups.push_back({net::NetPickupKind::AmmoCrate, 1150.0f, road_mid});
            initial_pickups.push_back({net::NetPickupKind::GrenadePack, 1950.0f, road_mid + 18.0f});
            initial_pickups.push_back({net::NetPickupKind::PainPills, 2750.0f, road_mid - 20.0f});
            initial_pickups.push_back({net::NetPickupKind::AmmoCrate, 3550.0f, road_mid + 15.0f});
            initial_pickups.push_back({net::NetPickupKind::Medkit, 4300.0f, road_mid - 15.0f});
        }
    }

    std::sort(initial_pickups.begin(), initial_pickups.end(),
              [](const InitialPickup& a, const InitialPickup& b) { return a.x < b.x; });
    const float loot_mult = std::clamp(preset_.loot_mult * threat_.loot_mult, 0.0f, 1.0f);
    const std::size_t candidate_count = initial_pickups.size();
    const std::size_t keep_count = std::min(
        candidate_count,
        static_cast<std::size_t>(std::max(1L, std::lround(static_cast<float>(candidate_count) * loot_mult))));
    if (keep_count < candidate_count) {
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
        if (mode_ == net::GameMode::Campaign) {
            ensure_kind(net::NetPickupKind::Medkit, net::NetPickupKind::AmmoCrate, true);
        }
        std::sort(kept.begin(), kept.end(),
                  [](const InitialPickup& a, const InitialPickup& b) { return a.x < b.x; });
        initial_pickups = std::move(kept);
    }
    for (std::size_t idx = 0; idx < initial_pickups.size(); ++idx) {
        const auto& pk = initial_pickups[idx];
        pending_pickups_.push_back(
            {pk.kind, pk.x, pk.y, kInitialPickupDelaySec + static_cast<float>(idx) * kPickupStaggerSec});
    }
}

void MatchRoom::spawn_from_director(const std::vector<SpawnRequest>& reqs) {
    if (reqs.empty()) return;

    float squad_x = active_map_.width * 0.5f;
    int count = 0;
    for (const auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier && a.alive) {
            squad_x += a.pos.x;
            ++count;
        }
    }
    if (count > 0) {
        squad_x = (squad_x - active_map_.width * 0.5f) / static_cast<float>(count);
    }

    for (std::size_t i = 0; i < reqs.size(); ++i) {
        const auto& req = reqs[i];
        const float offset = req.from_right_edge ? (980.0f + static_cast<float>(i) * 45.0f)
                                                 : -(980.0f + static_cast<float>(i) * 45.0f);
        const float sx = std::clamp(squad_x + offset, 64.0f, active_map_.width - 64.0f);
        const float sy = enemy_spawn_y(static_cast<float>((server_tick_ + i * 29) % 100) / 100.0f);
        spawn_enemy_at(req.enemy_id, {sx, sy, 0.0f}, !req.from_right_edge, req.alerted, req.hp_mult, req.speed_mult,
                       req.damage_mult);
    }
}

DirectorTelemetry MatchRoom::collect_telemetry() const noexcept {
    DirectorTelemetry t{};
    t.elapsed_sec = elapsed_sec_;
    float hp_sum = 0.0f;
    float x_sum = 0.0f;
    int soldiers = 0;
    int living_soldiers = 0;
    for (const auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier) {
            ++soldiers;
            if (a.alive) {
                hp_sum += (a.max_health > 0.0f ? (a.health / a.max_health) : 0.0f);
                x_sum += a.pos.x;
                ++living_soldiers;
            }
            if (!a.alive || a.downed || a.pinned_by_entity_id != 0) {
                ++t.downed_or_pinned;
            }
        } else if (a.alive) {
            const EnemyDef* edef = registry_.find_enemy(a.def_id);
            if (edef && edef->is_special) {
                ++t.active_specials;
            } else {
                ++t.active_commons;
            }
        }
    }
    t.player_count = std::max(1, living_soldiers);
    t.avg_hp_ratio = soldiers > 0 ? (hp_sum / static_cast<float>(soldiers)) : 0.0f;
    t.squad_x = living_soldiers > 0 ? (x_sum / static_cast<float>(living_soldiers)) : 240.0f;
    return t;
}

float MatchRoom::player_hp_mult() const noexcept {
    int living = 0;
    for (const auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier && a.alive) {
            ++living;
        }
    }
    return 1.0f + 0.15f * static_cast<float>(std::max(1, living) - 1);
}

void MatchRoom::submit_input(std::uint32_t player_id, const net::ClientInputMsg& input) {
    if (paused_) return;
    auto it = inputs_.find(player_id);
    if (it == inputs_.end()) return;
    if (it->second.has_input && input.input_seq < it->second.latest.input_seq) return;

    // Sanitize floats against NaN/Inf poisoning from untrusted/corrupted packets
    net::ClientInputMsg clean = input;
    clean.move_x = std::isfinite(clean.move_x) ? std::clamp(clean.move_x, -1.0f, 1.0f) : 0.0f;
    clean.move_y = std::isfinite(clean.move_y) ? std::clamp(clean.move_y, -1.0f, 1.0f) : 0.0f;
    clean.throw_charge = std::isfinite(clean.throw_charge) ? std::clamp(clean.throw_charge, 0.0f, 1.0f) : 0.0f;

    constexpr std::uint16_t kEdgeMask =
        net::InputFlags::kReload | net::InputFlags::kShove | net::InputFlags::kThrowRelease |
        net::InputFlags::kSwitchWeapon | net::InputFlags::kHealSelf | net::InputFlags::kCycleGrenade;
    it->second.latched_edges |= (clean.flags & kEdgeMask);
    if ((clean.flags & net::InputFlags::kThrowRelease) != 0) {
        it->second.latched_throw_charge = clean.throw_charge;
    }
    it->second.latest = clean;
    it->second.has_input = true;
}

bool MatchRoom::apply_cheat(std::uint32_t player_id, const net::CheatCmdReq& cmd, std::string& error_out) {
    if (!started_ || match_over_) {
        error_out = "Cheats can only be used during an active match.";
        return false;
    }

    SimActor* caller = nullptr;
    for (auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier && a.owner_player_id == player_id) {
            caller = &a;
            break;
        }
    }
    if (!caller) {
        error_out = "Caller soldier not found.";
        return false;
    }

    cheats_used_ = true;

    switch (cmd.action) {
        case net::CheatAction::ToggleGodMode:
            cheat_god_mode_ = !cheat_god_mode_;
            return true;

        case net::CheatAction::ToggleInfiniteAmmo:
            cheat_infinite_ammo_ = !cheat_infinite_ammo_;
            if (cheat_infinite_ammo_) {
                for (auto& a : actors_) {
                    if (a.kind != net::NetEntityKind::Soldier) continue;
                    const SoldierDef* sdef = registry_.find_soldier(a.def_id);
                    if (sdef) {
                        if (const WeaponDef* w = registry_.find_weapon(sdef->primary_weapon_id)) {
                            a.primary_mag = w->magazine_capacity;
                            a.primary_reserve = w->max_reserve_ammo;
                        }
                        a.frag_grenades = std::max(a.frag_grenades, 4);
                        a.smoke_grenades = std::max(a.smoke_grenades, 4);
                    }
                    a.skill_cooldown = 0.0f;
                }
            }
            return true;

        case net::CheatAction::SetHealthOne:
            caller->alive = true;
            caller->downed = false;
            caller->temp_health = 0.0f;
            caller->health = 1.0f;
            return true;

        case net::CheatAction::HealFull:
            release_pin_on_soldier(*caller);
            caller->alive = true;
            caller->downed = false;
            caller->downs_count = 0;
            caller->bleedout_timer = 0.0f;
            caller->revive_progress = 0.0f;
            caller->health = caller->max_health;
            caller->temp_health = 0.0f;
            caller->anim = net::NetAnimState::Idle;
            pending_events_.push_back({net::CombatEventKind::HealUsed, caller->pos, 0.0f, 64.0f, 0});
            return true;

        case net::CheatAction::KillAllEnemies: {
            for (auto& a : actors_) {
                if (a.kind == net::NetEntityKind::Enemy && a.alive) {
                    release_pin_from_jumper(a);
                    a.alive = false;
                    a.health = 0.0f;
                    a.anim = net::NetAnimState::Dead;
                    ++kills_;
                }
            }
            check_match_end();
            return true;
        }

        case net::CheatAction::SpawnEnemy: {
            const EnemyDef* edef = registry_.find_enemy(cmd.target_id);
            if (!edef) {
                error_out = "Unknown enemy id: " + cmd.target_id;
                return false;
            }
            const float dir = caller->facing_right ? 1.0f : -1.0f;
            const bool alerted = (edef->behavior_profile != "scream_summoner");
            const Vec3 desired{caller->pos.x + dir * 340.0f, caller->pos.y, 0.0f};
            spawn_enemy_at(edef->id, desired, !caller->facing_right, alerted);
            return true;
        }

        case net::CheatAction::SpawnPickup: {
            const auto kind = static_cast<net::NetPickupKind>(std::min<std::uint32_t>(cmd.param, 3U));
            const float dir = caller->facing_right ? 1.0f : -1.0f;
            spawn_pickup(kind, caller->pos.x + dir * 75.0f, caller->pos.y);
            return true;
        }

        case net::CheatAction::TriggerExtraction: {
            if (mode_ == net::GameMode::Campaign) {
                if (!extraction_active_) {
                    extraction_active_ = true;
                    extraction_trigger_x_ = std::min(active_map_.width - 140.0f, caller->pos.x + 120.0f);
                    pending_events_.push_back({net::CombatEventKind::ExtractionStarted,
                                               Vec3{extraction_trigger_x_, active_map_.road_y_min + 60.0f, 0.0f},
                                               0.0f, 220.0f, 0});
                    if (director_) {
                        spawn_from_director(director_->trigger_witch_horde(6, collect_telemetry()));
                    }
                }
            } else if (director_) {
                spawn_from_director(director_->trigger_witch_horde(8, collect_telemetry()));
            }
            return true;
        }
    }

    error_out = "Unsupported cheat command.";
    return false;
}

const WeaponDef* MatchRoom::active_weapon_for(const SimActor& soldier) const noexcept {
    const SoldierDef* sdef = registry_.find_soldier(soldier.def_id);
    if (!sdef) return nullptr;
    return registry_.find_weapon(soldier.using_sidearm ? sdef->sidearm_weapon_id : sdef->primary_weapon_id);
}

MatchRoom::SimActor* MatchRoom::find_actor_by_id(std::uint32_t entity_id) noexcept {
    for (auto& a : actors_) {
        if (a.entity_id == entity_id) return &a;
    }
    return nullptr;
}

MatchRoom::SimActor* MatchRoom::find_nearest_soldier(const SimActor& from, bool upright_only) noexcept {
    SimActor* best = nullptr;
    float best_dist_sq = 1e18f;
    for (auto& a : actors_) {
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

int MatchRoom::count_upright_soldiers() const noexcept {
    int count = 0;
    for (const auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier && a.alive && !a.downed) {
            ++count;
        }
    }
    return count;
}

void MatchRoom::release_pin_from_jumper(SimActor& jumper) {
    if (jumper.pinning_target_id == 0) return;
    if (auto* victim = find_actor_by_id(jumper.pinning_target_id)) {
        if (victim->pinned_by_entity_id == jumper.entity_id) {
            victim->pinned_by_entity_id = 0;
        }
    }
    jumper.pinning_target_id = 0;
    pending_events_.push_back({net::CombatEventKind::PinBreak, jumper.pos, 0.0f, 36.0f, 0});
}

void MatchRoom::release_pin_on_soldier(SimActor& soldier) {
    if (soldier.pinned_by_entity_id == 0) return;
    if (auto* jumper = find_actor_by_id(soldier.pinned_by_entity_id)) {
        if (jumper->pinning_target_id == soldier.entity_id) {
            jumper->pinning_target_id = 0;
        }
    }
    soldier.pinned_by_entity_id = 0;
    pending_events_.push_back({net::CombatEventKind::PinBreak, soldier.pos, 0.0f, 36.0f, 0});
}

void MatchRoom::apply_damage_to_soldier(SimActor& soldier, float amount) {
    if (!soldier.alive || amount <= 0.0f || cheat_god_mode_) return;

    soldier.hit_flash = 1.0f;
    if (soldier.downed) {
        // Damage while downed accelerates bleedout
        soldier.bleedout_timer = std::max(0.0f, soldier.bleedout_timer - amount * 0.15f);
        if (soldier.bleedout_timer <= 0.0f) {
            release_pin_on_soldier(soldier);
            soldier.alive = false;
            soldier.downed = false;
            soldier.health = 0.0f;
            soldier.anim = net::NetAnimState::Dead;
        }
        return;
    }

    // Temporary health (Pain Pills) absorbs incoming damage before real HP
    if (soldier.temp_health > 0.0f) {
        const float absorbed = std::min(soldier.temp_health, amount);
        soldier.temp_health -= absorbed;
        amount -= absorbed;
        if (amount <= 0.0f) {
            return;
        }
    }

    soldier.health -= amount;
    if (soldier.health > 0.0f) {
        return;
    }

    const auto& gp = registry_.gameplay_config();
    ++soldier.downs_count;
    if (soldier.downs_count >= gp.max_downs_before_death) {
        release_pin_on_soldier(soldier);
        soldier.health = 0.0f;
        soldier.downed = false;
        soldier.alive = false;
        soldier.anim = net::NetAnimState::Dead;
        return;
    }

    soldier.downed = true;
    soldier.health = 1.0f;
    soldier.bleedout_timer = gp.downed_bleedout_sec;
    soldier.revive_progress = 0.0f;
    soldier.using_sidearm = true; // Last Stand sidearm!
    soldier.anim = net::NetAnimState::Hurt;
    pending_events_.push_back({net::CombatEventKind::Downed, soldier.pos, 0.0f, 48.0f, 0});
}

void MatchRoom::apply_damage_to_enemy(SimActor& enemy, float amount, float knockback_x, float knockback_z,
                                      bool from_right_side, bool pierces_guard, bool explosive) {
    if (!enemy.alive || amount <= 0.0f) return;

    const EnemyDef* edef = registry_.find_enemy(enemy.def_id);
    float final_damage = amount;

    // Spear frontal Protect guard mitigation (bypassed by flanking, explosives, or Scout piercing rounds)
    if (edef && edef->behavior_profile == "frontal_guard_charger" && enemy.guarding && !pierces_guard && !explosive) {
        const bool attack_hits_front = (enemy.facing_right == from_right_side);
        if (attack_hits_front) {
            final_damage *= enemy_param(*edef, "frontal_block_multiplier", 0.20f);
            pending_events_.push_back(
                {net::CombatEventKind::GuardBlock, Vec3{enemy.pos.x, enemy.pos.y, 60.0f}, 0.0f, 34.0f, 0});
        }
    }

    // Startle passive Witch on any damage!
    const bool was_alerted = enemy.alerted;
    enemy.alerted = true;
    if (edef && edef->behavior_profile == "scream_summoner" && !was_alerted) {
        enemy.special_cooldown = 0.0f; // Trigger scream immediately on next AI step
    }

    const bool is_jumper = (edef && edef->behavior_profile == "leap_pinner");
    const bool was_pinning = (enemy.pinning_target_id != 0);
    const bool jumper_poised =
        is_jumper && !explosive && !was_pinning && (enemy.leaping || enemy.telegraph_timer > 0.0f);
    const float kb_scale = jumper_poised ? 0.25f : 1.0f;

    enemy.health -= final_damage;
    enemy.hit_flash = 1.0f;
    enemy.vel.x += knockback_x * kb_scale;
    if (knockback_z > 0.0f) {
        enemy.vel.z = std::max(enemy.vel.z, knockback_z);
    }

    if (enemy.health <= 0.0f) {
        release_pin_from_jumper(enemy);
        enemy.health = 0.0f;
        enemy.alive = false;
        enemy.guarding = false;
        enemy.leaping = false;
        enemy.telegraph_timer = 0.0f;
        enemy.anim = net::NetAnimState::Dead;
        ++kills_;
    } else if (explosive) {
        if (was_pinning) {
            release_pin_from_jumper(enemy);
        }
        enemy.leaping = false;
        enemy.telegraph_timer = 0.0f;
        enemy.anim = net::NetAnimState::Hurt;
        enemy.action_lock_timer = std::max(enemy.action_lock_timer, 0.22f);
    } else if (jumper_poised) {
        // Non-explosive gunfire damages a crouching or airborne Jumper without freezing
        // telegraph_timer, overwriting anim, or skipping landing impact; lethal damage,
        // melee shove, smoke stun, and explosions still counter it.
    } else if (!enemy.guarding || pierces_guard) {
        if (was_pinning && final_damage >= 25.0f) {
            release_pin_from_jumper(enemy);
        }
        enemy.anim = net::NetAnimState::Hurt;
        const float lock_sec = (is_jumper && !was_pinning) ? 0.06f : 0.22f;
        enemy.action_lock_timer = std::max(enemy.action_lock_timer, lock_sec);
    }
}

void MatchRoom::move_actor_with_collisions(SimActor& actor, float dx, float dy, bool ignore_entities) {
    auto blocked = [&](const Vec3& candidate) {
        const FootprintBox box{candidate, actor.half_w, actor.half_d, actor.height};
        if (collides_any_obstacle(box)) return true;
        if (ignore_entities) return false;
        for (const auto& other : actors_) {
            if (other.entity_id == actor.entity_id || !other.alive) continue;
            if (actor.pinned_by_entity_id == other.entity_id || actor.pinning_target_id == other.entity_id) continue;
            // Same-faction actors use soft separation instead of hard blocking so hordes and
            // bot squads don't gridlock each other in narrow lanes around obstacles.
            if (actor.kind == other.kind) continue;
            if (box.collides_with(other.footprint())) return true;
        }
        return false;
    };

    Vec3 next_x = actor.pos;
    next_x.x += dx;
    if (active_map_.circular_wrap) {
        next_x.x = wrap_x(next_x.x, active_map_.width);
    } else {
        next_x.x = std::clamp(next_x.x, 48.0f, active_map_.width - 48.0f);
    }
    if (!blocked(next_x)) {
        actor.pos.x = next_x.x;
    }

    Vec3 next_y = actor.pos;
    next_y.y = std::clamp(next_y.y + dy, active_map_.road_y_min, active_map_.road_y_max);
    if (!blocked(next_y)) {
        actor.pos.y = next_y.y;
    }
}

void MatchRoom::compute_ai_steering(SimActor& actor, float dx_target, float dy_target, float speed, float dt,
                                    float depth_ratio, float& out_mx, float& out_my) const noexcept {
    actor.nav_detour_timer = std::max(0.0f, actor.nav_detour_timer - dt);

    float mx = (std::abs(dx_target) > 4.0f) ? (dx_target > 0.0f ? 1.0f : -1.0f) : 0.0f;
    float my = (std::abs(dy_target) > 4.0f) ? std::clamp(dy_target / 28.0f, -1.0f, 1.0f) : 0.0f;

    auto rel_x_to = [&](float target_x) -> float {
        return active_map_.circular_wrap ? wrapped_delta_x(actor.pos.x, target_x, active_map_.width)
                                         : (target_x - actor.pos.x);
    };

    // 1. Horizontal lookahead probe: find nearest obstacle blocking our X path
    const ObstaclePlacement* blocking_obs = nullptr;
    if (mx != 0.0f) {
        const float lookahead_x = std::max(actor.half_w + 18.0f, speed * dt * 2.5f);
        const float swept_min_x = (mx > 0.0f) ? -actor.half_w : (-actor.half_w - lookahead_x);
        const float swept_max_x = (mx > 0.0f) ? (actor.half_w + lookahead_x) : actor.half_w;
        float best_dist = 1e18f;

        for (const auto& obs : active_map_.obstacles) {
            const float obs_h = obs.blocks_bullets ? 72.0f : 12.0f;
            if (actor.pos.z >= obs_h) continue;
            const float rel_x = rel_x_to(obs.x);
            if (rel_x * mx <= -obs.half_w) continue;
            const bool overlap_x = (swept_min_x < rel_x + obs.half_w) && (swept_max_x > rel_x - obs.half_w);
            const bool overlap_y =
                (actor.pos.y - actor.half_d < obs.y + obs.half_d) && (actor.pos.y + actor.half_d > obs.y - obs.half_d);
            if (overlap_x && overlap_y && std::abs(rel_x) < best_dist) {
                best_dist = std::abs(rel_x);
                blocking_obs = &obs;
            }
        }
    }

    if (blocking_obs) {
        constexpr float kLaneMargin = 6.0f;
        constexpr float kPassClearance = 4.0f;
        const float raw_top = blocking_obs->y - blocking_obs->half_d - actor.half_d - kLaneMargin;
        const float raw_bot = blocking_obs->y + blocking_obs->half_d + actor.half_d + kLaneMargin;
        const float y_top = std::clamp(raw_top, active_map_.road_y_min, active_map_.road_y_max);
        const float y_bot = std::clamp(raw_bot, active_map_.road_y_min, active_map_.road_y_max);

        const bool top_ok =
            (y_top <= blocking_obs->y - blocking_obs->half_d - actor.half_d - kPassClearance) &&
            !collides_any_obstacle(FootprintBox{
                Vec3{blocking_obs->x, y_top, actor.pos.z}, actor.half_w, actor.half_d + kPassClearance, actor.height});
        const bool bot_ok =
            (y_bot >= blocking_obs->y + blocking_obs->half_d + actor.half_d + kPassClearance) &&
            !collides_any_obstacle(FootprintBox{
                Vec3{blocking_obs->x, y_bot, actor.pos.z}, actor.half_w, actor.half_d + kPassClearance, actor.height});

        float chosen_y = actor.pos.y;
        const float target_y = actor.pos.y + dy_target;
        if (top_ok && !bot_ok) {
            chosen_y = y_top;
        } else if (bot_ok && !top_ok) {
            chosen_y = y_bot;
        } else if (top_ok && bot_ok) {
            if (actor.nav_detour_timer > 0.0f) {
                // Keep hysteresis with current detour so we don't flip mid-bypass
                chosen_y = (std::abs(y_top - actor.nav_detour_y) <= std::abs(y_bot - actor.nav_detour_y)) ? y_top : y_bot;
            } else {
                const float cost_top = std::abs(y_top - actor.pos.y) + 0.25f * std::abs(y_top - target_y);
                const float cost_bot = std::abs(y_bot - actor.pos.y) + 0.25f * std::abs(y_bot - target_y);
                chosen_y = (cost_top <= cost_bot) ? y_top : y_bot;
            }
        } else {
            // Both lanes tight: bias toward whichever road edge gives more clearance
            chosen_y = (std::abs(active_map_.road_y_min - blocking_obs->y) >=
                        std::abs(active_map_.road_y_max - blocking_obs->y))
                           ? active_map_.road_y_min
                           : active_map_.road_y_max;
        }

        actor.nav_detour_y = chosen_y;
        actor.nav_detour_timer = 0.45f;
    } else if (actor.nav_detour_timer > 0.0f) {
        // Release detour early once we've cleared every obstacle's X-span
        bool alongside_obstacle = false;
        for (const auto& obs : active_map_.obstacles) {
            const float rel_x = rel_x_to(obs.x);
            if (std::abs(rel_x) < obs.half_w + actor.half_w + 6.0f) {
                alongside_obstacle = true;
                break;
            }
        }
        if (!alongside_obstacle) {
            actor.nav_detour_timer = 0.0f;
        }
    }

    // 2. Apply active horizontal detour
    if (actor.nav_detour_timer > 0.0f) {
        const float dy_detour = actor.nav_detour_y - actor.pos.y;
        if (std::abs(dy_detour) > 1.5f || blocking_obs != nullptr) {
            if (std::abs(dy_detour) > 1.5f) {
                my = (dy_detour > 0.0f) ? 1.0f : -1.0f;
            } else {
                my = 0.0f;
            }
            if (mx != 0.0f) {
                Vec3 probe_x = actor.pos;
                probe_x.x += mx * std::max(6.0f, speed * dt);
                if (active_map_.circular_wrap) {
                    probe_x.x = wrap_x(probe_x.x, active_map_.width);
                }
                if (collides_any_obstacle(FootprintBox{probe_x, actor.half_w, actor.half_d, actor.height})) {
                    // Dedicate full movement speed to sliding vertically clear of the obstacle face
                    mx = 0.0f;
                }
            }
        } else {
            // Reached bypass lane: hold steady Y while gliding past the obstacle
            my = 0.0f;
        }
    } else if (mx == 0.0f && my != 0.0f) {
        // 3. Pure vertical movement (e.g. bot aligning in depth): strafe past blocking obstacle
        Vec3 probe_y = actor.pos;
        probe_y.y = std::clamp(probe_y.y + my * std::max(8.0f, speed * depth_ratio * dt), active_map_.road_y_min,
                               active_map_.road_y_max);
        if (const auto* vobs = find_blocking_obstacle(FootprintBox{probe_y, actor.half_w, actor.half_d, actor.height})) {
            const float rel_x = rel_x_to(vobs->x);
            mx = (rel_x >= 0.0f) ? -1.0f : 1.0f;
            my = 0.0f;
        }
    }

    out_mx = mx;
    out_my = my;
}

void MatchRoom::apply_soft_separation(float dt) {
    constexpr float kSepSpeedX = 75.0f;
    constexpr float kSepSpeedY = 55.0f;

    for (std::size_t i = 0; i < actors_.size(); ++i) {
        auto& a = actors_[i];
        if (!a.alive || a.downed || a.leaping || a.pinned_by_entity_id != 0 || a.pinning_target_id != 0) continue;
        // Never nudge human players unexpectedly; only separate AI actors (enemies & bot soldiers)
        if (a.kind == net::NetEntityKind::Soldier && !a.is_bot) continue;

        float push_x = 0.0f;
        float push_y = 0.0f;
        for (std::size_t j = 0; j < actors_.size(); ++j) {
            if (i == j) continue;
            const auto& b = actors_[j];
            if (!b.alive || b.kind != a.kind || b.leaping) continue;

            const float dx = active_map_.circular_wrap ? wrapped_delta_x(b.pos.x, a.pos.x, active_map_.width)
                                                       : (a.pos.x - b.pos.x);
            const float dy = a.pos.y - b.pos.y;
            const float min_x = a.half_w + b.half_w;
            const float min_y = a.half_d + b.half_d;
            const float ov_x = min_x - std::abs(dx);
            const float ov_y = min_y - std::abs(dy);
            if (ov_x > 2.0f && ov_y > 2.0f) {
                const float sx = (dx != 0.0f) ? (dx > 0.0f ? 1.0f : -1.0f) : ((a.entity_id % 2 == 0) ? 1.0f : -1.0f);
                const float sy = (dy != 0.0f) ? (dy > 0.0f ? 1.0f : -1.0f) : ((a.entity_id % 2 == 0) ? 1.0f : -1.0f);
                if (ov_y <= ov_x) {
                    push_y += sy;
                } else {
                    push_x += sx;
                }
            } else if (a.kind == net::NetEntityKind::Enemy && a.nav_detour_timer <= 0.0f &&
                       std::abs(dx) < min_x + 36.0f && std::abs(dy) < min_y + 14.0f) {
                const float sy = (dy != 0.0f) ? (dy > 0.0f ? 1.0f : -1.0f) : ((a.entity_id % 2 == 0) ? 1.0f : -1.0f);
                push_y += 0.55f * sy;
            }
        }

        if (push_x != 0.0f || push_y != 0.0f) {
            const float len = std::hypot(push_x, push_y);
            const float nx = (len > 0.0f) ? (push_x / len) : 0.0f;
            const float ny = (len > 0.0f) ? (push_y / len) : 0.0f;
            move_actor_with_collisions(a, nx * kSepSpeedX * dt, ny * kSepSpeedY * dt, /*ignore_entities=*/true);
        }
    }
}

void MatchRoom::handle_soldier_switch_weapon(SimActor& soldier) {
    if (soldier.downed || soldier.pinned_by_entity_id != 0) return;
    if (!soldier.using_sidearm) {
        soldier.using_sidearm = true;
    } else if (soldier.primary_mag > 0 || soldier.primary_reserve != 0) {
        soldier.using_sidearm = false;
    }
}

void MatchRoom::handle_soldier_cycle_grenade(SimActor& soldier) {
    if (soldier.frag_grenades > 0 && soldier.smoke_grenades > 0) {
        soldier.selected_smoke = !soldier.selected_smoke;
    } else if (soldier.smoke_grenades > 0) {
        soldier.selected_smoke = true;
    } else {
        soldier.selected_smoke = false;
    }
}

void MatchRoom::handle_soldier_shoot(SimActor& soldier) {
    if (soldier.fire_cooldown > 0.0f || soldier.action_lock_timer > 0.0f || soldier.pinned_by_entity_id != 0) {
        return;
    }
    if (soldier.downed) {
        soldier.using_sidearm = true;
    }

    const WeaponDef* wdef = active_weapon_for(soldier);
    if (!wdef) return;

    int& mag = soldier.using_sidearm ? soldier.sidearm_mag : soldier.primary_mag;
    int& reserve = soldier.using_sidearm ? soldier.sidearm_mag : soldier.primary_reserve;
    const bool infinite_reserve = soldier.using_sidearm || (wdef->max_reserve_ammo < 0);

    if (!cheat_infinite_ammo_) {
        if (mag <= 0) {
            if (!infinite_reserve && reserve <= 0) {
                // Auto-fallback to infinite backup sidearm when primary is completely dry!
                soldier.using_sidearm = true;
                return;
            }
            handle_soldier_reload(soldier);
            return;
        }
        --mag;
    } else {
        mag = wdef->magazine_capacity;
    }
    bullets_fired_ += static_cast<std::uint32_t>(std::max(1, wdef->bullets_per_burst));
    const float downed_penalty = soldier.downed ? 1.45f : 1.0f;
    soldier.fire_cooldown = wdef->fire_cooldown_sec * downed_penalty;
    soldier.action_lock_timer = std::min(0.22f, wdef->fire_cooldown_sec);
    soldier.anim = net::NetAnimState::Shoot;

    const float dir = soldier.facing_right ? 1.0f : -1.0f;
    const Vec3 muzzle{soldier.pos.x + dir * 56.0f, soldier.pos.y, soldier.downed ? 24.0f : 64.0f};
    const FootprintBox shooter_box = soldier.footprint();

    // Gunfire alerts nearby common infected (not passive Witches unless actually hit!)
    for (auto& other : actors_) {
        if (other.kind == net::NetEntityKind::Enemy && other.alive && !other.alerted) {
            const EnemyDef* edef = registry_.find_enemy(other.def_id);
            if (edef && edef->behavior_profile != "scream_summoner" &&
                std::abs(other.pos.x - soldier.pos.x) < edef->sight_radius * 1.15f) {
                other.alerted = true;
            }
        }
    }

    struct HitCand {
        SimActor* enemy = nullptr;
        float dist = 0.0f;
        bool headshot = false;
    };
    std::vector<HitCand> candidates;
    for (auto& other : actors_) {
        if (other.kind != net::NetEntityKind::Enemy || !other.alive) continue;
        const float dx = (other.pos.x - soldier.pos.x) * dir;
        if (dx < 0.0f || dx > wdef->max_range) continue;
        const FootprintBox target_box = other.footprint();
        if (shooter_box.aligned_in_depth(target_box)) {
            candidates.push_back({&other, dx, false});
        } else if (shooter_box.aligned_for_headshot(target_box)) {
            candidates.push_back({&other, dx, true});
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.dist < b.dist; });

    float end_x = std::clamp(soldier.pos.x + dir * wdef->max_range, 0.0f, active_map_.width);
    float pierce_mult = 1.0f;
    for (const auto& cand : candidates) {
        float dist_factor = 1.0f;
        if (cand.dist > wdef->close_range) {
            const float t = std::clamp(
                (cand.dist - wdef->close_range) / std::max(1.0f, wdef->max_range - wdef->close_range), 0.0f, 1.0f);
            dist_factor = 1.0f + (wdef->long_range_damage_multiplier - 1.0f) * t;
        }
        const float headshot_mult = cand.headshot ? 2.0f : 1.0f;
        const float dealt = wdef->damage * dist_factor * pierce_mult * headshot_mult;
        const bool from_right = (soldier.pos.x > cand.enemy->pos.x);
        apply_damage_to_enemy(*cand.enemy, dealt, dir * (wdef->pierces_targets ? 220.0f : 95.0f), 0.0f, from_right,
                              wdef->pierces_frontal_guard, false);

        pending_events_.push_back({net::CombatEventKind::Hit,
                                   Vec3{cand.enemy->pos.x, cand.enemy->pos.y, cand.headshot ? 104.0f : 58.0f},
                                   0.0f, cand.headshot ? 52.0f : 36.0f,
                                   cand.headshot ? std::uint8_t{1} : std::uint8_t{0}});

        if (!wdef->pierces_targets) {
            end_x = cand.enemy->pos.x;
            break;
        }
        pierce_mult *= wdef->pierce_falloff;
    }

    std::uint8_t shot_flags = 0;
    if (wdef->pierces_targets) shot_flags |= 1U;
    if (wdef->fire_cooldown_sec <= 0.18f) shot_flags |= 2U;
    if (soldier.using_sidearm) shot_flags |= 4U;
    pending_events_.push_back({net::CombatEventKind::Shot, muzzle, end_x, 54.0f, shot_flags});
}

void MatchRoom::handle_soldier_reload(SimActor& soldier) {
    if (soldier.action_lock_timer > 0.0f || soldier.pinned_by_entity_id != 0) return;
    const WeaponDef* wdef = active_weapon_for(soldier);
    if (!wdef) return;

    if (soldier.using_sidearm || wdef->max_reserve_ammo < 0) {
        if (soldier.sidearm_mag >= wdef->magazine_capacity) return;
        soldier.sidearm_mag = wdef->magazine_capacity;
    } else {
        if (soldier.primary_mag >= wdef->magazine_capacity) return;
        if (soldier.primary_reserve == 0) {
            soldier.using_sidearm = true;
            return;
        }
        const int needed = wdef->magazine_capacity - soldier.primary_mag;
        const int take = std::min(needed, soldier.primary_reserve);
        soldier.primary_mag += take;
        soldier.primary_reserve -= take;
    }
    soldier.action_lock_timer = std::min(1.1f, wdef->reload_time_sec * 0.55f);
    soldier.anim = net::NetAnimState::Reload;
}

void MatchRoom::handle_soldier_shove(SimActor& soldier) {
    if (soldier.downed || soldier.pinned_by_entity_id != 0 || soldier.shove_cooldown > 0.0f ||
        soldier.action_lock_timer > 0.0f) {
        return;
    }
    const auto& gp = registry_.gameplay_config();
    soldier.shove_cooldown = gp.shove_cooldown_sec;
    soldier.action_lock_timer = std::min(0.26f, gp.shove_cooldown_sec * 0.8f);
    soldier.anim = net::NetAnimState::Melee;

    const float dir = soldier.facing_right ? 1.0f : -1.0f;
    pending_events_.push_back({net::CombatEventKind::Shove, soldier.pos, soldier.pos.x + dir * 80.0f, 40.0f, 0});

    for (auto& other : actors_) {
        if (other.kind != net::NetEntityKind::Enemy || !other.alive) continue;
        const float dx = (other.pos.x - soldier.pos.x) * dir;
        const float dy = std::abs(other.pos.y - soldier.pos.y);
        if (dx >= -28.0f && dx <= 145.0f && dy <= 52.0f) {
            // Shove breaks Jumper pins, interrupts leaps & Spear charges, deals melee damage,
            // and pushes enemies firmly back along the ground (never launching them into the air).
            release_pin_from_jumper(other);
            other.leaping = false;
            other.guarding = false;
            other.telegraph_timer = 0.0f;
            other.charge_timer = 0.0f;
            const bool from_right = (soldier.pos.x > other.pos.x);
            apply_damage_to_enemy(other, gp.shove_damage, dir * gp.shove_knockback * 3.0f, 0.0f, from_right, true, false);
            other.action_lock_timer = std::max(other.action_lock_timer, 0.45f);
        }
    }
}

void MatchRoom::handle_soldier_throw(SimActor& soldier, float charge_ratio) {
    if (soldier.downed || soldier.pinned_by_entity_id != 0 || soldier.skill_cooldown > 0.0f) {
        return;
    }
    const SoldierDef* sdef = registry_.find_soldier(soldier.def_id);
    if (!sdef) return;

    if (sdef->signature_skill_id == "airstrike") {
        soldier.action_lock_timer = 0.45f;
        soldier.anim = net::NetAnimState::Grenade;
        soldier.skill_cooldown = cheat_infinite_ammo_ ? 0.4f : sdef->skill_cooldown_sec;

        for (int i = 0; i < 6; ++i) {
            const float drop_x = std::clamp(soldier.pos.x - 750.0f + static_cast<float>(i) * 300.0f,
                                            100.0f, active_map_.width - 100.0f);
            if (std::abs(drop_x - soldier.pos.x) < 175.0f) continue; // Safe buffer around P90 caller
            const float drop_y = active_map_.road_y_min +
                                 (active_map_.road_y_max - active_map_.road_y_min) *
                                     (0.2f + 0.65f * static_cast<float>((i * 41) % 100) / 100.0f);
            SimProjectile bomb;
            bomb.proj_id = next_proj_id_++;
            bomb.kind = net::NetProjectileKind::AirstrikeBomb;
            bomb.pos = Vec3{drop_x, drop_y, 760.0f + static_cast<float>(i) * 115.0f};
            bomb.vel = Vec3{0.0f, 0.0f, -140.0f};
            bomb.blast_rx = 185.0f;
            bomb.blast_ry = 75.0f;
            bomb.damage = 110.0f;
            projectiles_.push_back(bomb);
        }
        return;
    }

    // Auto-select available grenade type
    if (soldier.selected_smoke && soldier.smoke_grenades <= 0 && soldier.frag_grenades > 0) {
        soldier.selected_smoke = false;
    } else if (!soldier.selected_smoke && soldier.frag_grenades <= 0 && soldier.smoke_grenades > 0) {
        soldier.selected_smoke = true;
    }

    const bool throwing_smoke = soldier.selected_smoke;
    int& stock = throwing_smoke ? soldier.smoke_grenades : soldier.frag_grenades;
    if (!cheat_infinite_ammo_) {
        if (stock <= 0) {
            return;
        }
        --stock;
    }

    soldier.action_lock_timer = 0.42f;
    soldier.anim = net::NetAnimState::Grenade;
    soldier.skill_cooldown = cheat_infinite_ammo_ ? 0.35f : std::max(1.5f, sdef->skill_cooldown_sec);

    const float dir = soldier.facing_right ? 1.0f : -1.0f;
    const float clamped = std::clamp(charge_ratio, 0.0f, 1.0f);

    SimProjectile gren;
    gren.proj_id = next_proj_id_++;
    gren.kind = throwing_smoke ? net::NetProjectileKind::SmokeGrenade : net::NetProjectileKind::FragGrenade;
    gren.pos = Vec3{soldier.pos.x + dir * 24.0f, soldier.pos.y, 68.0f};
    gren.vel = Vec3{dir * (240.0f + clamped * 460.0f), 0.0f, 360.0f + clamped * 220.0f};
    if (throwing_smoke) {
        gren.blast_rx = 185.0f;
        gren.blast_ry = 75.0f;
        gren.damage = 0.0f;
        gren.hazard_duration = 8.0f;
    }
    projectiles_.push_back(gren);
}

void MatchRoom::handle_soldier_heal_self(SimActor& soldier) {
    if (!soldier.alive || soldier.downed || soldier.pinned_by_entity_id != 0) return;

    if (soldier.consumable == net::NetConsumableKind::Medkit) {
        if (soldier.health >= soldier.max_health && soldier.downs_count == 0) return;
        const float missing = std::max(0.0f, soldier.max_health - soldier.health);
        soldier.health = std::min(soldier.max_health, soldier.health + missing * 0.80f);
        soldier.downs_count = 0;
        soldier.consumable = net::NetConsumableKind::None;
        pending_events_.push_back({net::CombatEventKind::HealUsed, soldier.pos, 0.0f, 52.0f, 0});
    } else if (soldier.consumable == net::NetConsumableKind::PainPills) {
        const float room_hp = std::max(0.0f, soldier.max_health - soldier.health);
        soldier.temp_health = std::min(room_hp, soldier.temp_health + 50.0f);
        soldier.consumable = net::NetConsumableKind::None;
        pending_events_.push_back({net::CombatEventKind::HealUsed, soldier.pos, 0.0f, 44.0f, 1});
    }
}

void MatchRoom::handle_soldier_interact(SimActor& soldier, float dt) {
    if (soldier.downed || soldier.pinned_by_entity_id != 0) return;

    const auto& gp = registry_.gameplay_config();
    const float channel_sec = std::max(0.25f, gp.revive_channel_sec);

    // 1. Priority: Revive nearby downed teammate
    for (auto& ally : actors_) {
        if (ally.kind != net::NetEntityKind::Soldier || ally.entity_id == soldier.entity_id) continue;
        if (!ally.alive || !ally.downed) continue;

        const float dx = std::abs(ally.pos.x - soldier.pos.x);
        const float dy = std::abs(ally.pos.y - soldier.pos.y);
        if (dx <= 95.0f && dy <= 48.0f) {
            ally.being_revived_this_tick = true;
            ally.revive_progress = std::min(1.0f, ally.revive_progress + dt / channel_sec);
            if (ally.revive_progress >= 1.0f) {
                ally.downed = false;
                ally.health = ally.max_health * gp.revive_health_ratio;
                ally.bleedout_timer = 0.0f;
                ally.revive_progress = 0.0f;
                ally.using_sidearm = false;
                ally.anim = net::NetAnimState::Idle;
                pending_events_.push_back({net::CombatEventKind::Revived, ally.pos, 0.0f, 52.0f, 0});
            }
            return;
        }
    }

    // 2. Collect nearby supply pickup crate
    for (auto it = pickups_.begin(); it != pickups_.end(); ++it) {
        const float dx = std::abs(it->x - soldier.pos.x);
        const float dy = std::abs(it->y - soldier.pos.y);
        if (dx > 76.0f || dy > 44.0f) continue;

        const SoldierDef* sdef = registry_.find_soldier(soldier.def_id);
        const WeaponDef* primary = sdef ? registry_.find_weapon(sdef->primary_weapon_id) : nullptr;
        bool consumed = false;

        switch (it->kind) {
            case net::NetPickupKind::AmmoCrate:
                if (primary) {
                    soldier.primary_reserve = primary->max_reserve_ammo;
                    if (soldier.primary_mag <= 0) soldier.primary_mag = primary->magazine_capacity;
                    consumed = true;
                }
                break;
            case net::NetPickupKind::Medkit:
                if (soldier.consumable != net::NetConsumableKind::Medkit) {
                    soldier.consumable = net::NetConsumableKind::Medkit;
                    consumed = true;
                }
                break;
            case net::NetPickupKind::PainPills:
                if (soldier.consumable == net::NetConsumableKind::None) {
                    soldier.consumable = net::NetConsumableKind::PainPills;
                    consumed = true;
                }
                break;
            case net::NetPickupKind::GrenadePack:
                if (sdef && sdef->max_grenades > 0 &&
                    (soldier.frag_grenades < sdef->max_grenades || soldier.smoke_grenades < sdef->max_grenades)) {
                    soldier.frag_grenades = std::min(sdef->max_grenades, soldier.frag_grenades + 1);
                    soldier.smoke_grenades = std::min(sdef->max_grenades, soldier.smoke_grenades + 1);
                    consumed = true;
                }
                break;
        }

        if (consumed) {
            pending_events_.push_back({net::CombatEventKind::PickupCollected, Vec3{it->x, it->y, 20.0f}, 0.0f, 40.0f,
                                       static_cast<std::uint8_t>(it->kind)});
            pickups_.erase(it);
            return;
        }
    }

    // 3. Heal injured upright teammate with equipped Medkit
    if (soldier.consumable == net::NetConsumableKind::Medkit) {
        for (auto& ally : actors_) {
            if (ally.kind != net::NetEntityKind::Soldier || ally.entity_id == soldier.entity_id) continue;
            if (!ally.alive || ally.downed || ally.health >= ally.max_health * 0.9f) continue;
            if (std::abs(ally.pos.x - soldier.pos.x) <= 90.0f && std::abs(ally.pos.y - soldier.pos.y) <= 45.0f) {
                const float missing = std::max(0.0f, ally.max_health - ally.health);
                ally.health = std::min(ally.max_health, ally.health + missing * 0.80f);
                ally.downs_count = 0;
                soldier.consumable = net::NetConsumableKind::None;
                pending_events_.push_back({net::CombatEventKind::HealUsed, ally.pos, 0.0f, 52.0f, 0});
                return;
            }
        }
    }
}

void MatchRoom::spawn_survival_supply_drop() {
    if (pickups_.size() >= 10) return;
    const auto tel = collect_telemetry();
    const float mid_y = (active_map_.road_y_min + active_map_.road_y_max) * 0.5f;
    const float drop_x = std::clamp(tel.squad_x + 260.0f, 180.0f, active_map_.width - 180.0f);
    spawn_pickup(net::NetPickupKind::AmmoCrate, drop_x, mid_y - 22.0f);
    spawn_pickup(((director_ && director_->wave_number() % 2 == 0) ? net::NetPickupKind::Medkit
                                                                   : net::NetPickupKind::PainPills),
                 drop_x + 70.0f, mid_y + 22.0f);
    if (preset_.loot_mult * threat_.loot_mult >= 0.6f) {
        spawn_pickup(net::NetPickupKind::GrenadePack, drop_x + 140.0f, mid_y);
    }
}

void MatchRoom::update_campaign_extraction(float dt) {
    if (mode_ != net::GameMode::Campaign || match_over_) return;

    if (!extraction_active_) {
        for (const auto& a : actors_) {
            if (a.kind == net::NetEntityKind::Soldier && a.alive && !a.downed && a.pos.x >= extraction_trigger_x_) {
                extraction_active_ = true;
                pending_events_.push_back(
                    {net::CombatEventKind::ExtractionStarted, Vec3{extraction_trigger_x_, a.pos.y, 40.0f}, 0.0f, 220.0f, 0});
                if (director_) {
                    spawn_from_director(director_->trigger_witch_horde(8, collect_telemetry()));
                }
                break;
            }
        }
        return;
    }

    extraction_timer_ = std::max(0.0f, extraction_timer_ - dt);
    if (extraction_timer_ <= 0.0f && count_upright_soldiers() > 0) {
        match_over_ = true;
        victory_ = true;
    }
}

float MatchRoom::pick_offlane_y(float target_y, float preferred_offset) const noexcept {
    float candidate = std::clamp(target_y + preferred_offset, active_map_.road_y_min, active_map_.road_y_max);
    if (std::abs(preferred_offset) >= 40.0f && std::abs(candidate - target_y) < 32.0f) {
        candidate = std::clamp(target_y - preferred_offset, active_map_.road_y_min, active_map_.road_y_max);
    }
    return candidate;
}

void MatchRoom::update_enemy_ai(SimActor& enemy, float dt) {
    enemy.attack_cooldown = std::max(0.0f, enemy.attack_cooldown - dt);
    enemy.special_cooldown = std::max(0.0f, enemy.special_cooldown - dt);
    enemy.smoke_stun_timer = std::max(0.0f, enemy.smoke_stun_timer - dt);

    // Knockback, airborne leap velocity, and vertical Z physics
    if (std::abs(enemy.vel.x) > 1.0f || std::abs(enemy.vel.y) > 1.0f) {
        const bool sliding_knockback = std::abs(enemy.vel.x) > 160.0f;
        move_actor_with_collisions(enemy, enemy.vel.x * dt, enemy.vel.y * dt, enemy.leaping || sliding_knockback);
        const float drag = std::exp((enemy.leaping ? -1.4f : -6.2f) * dt);
        enemy.vel.x *= drag;
        enemy.vel.y *= drag;
    }
    const bool was_leaping = enemy.leaping;
    if (enemy.pos.z > 0.0f || enemy.vel.z > 0.0f) {
        enemy.pos.z += enemy.vel.z * dt;
        enemy.vel.z -= kGravityZ * dt;
        if (enemy.pos.z <= 0.0f) {
            enemy.pos.z = 0.0f;
            enemy.vel.z = 0.0f;
            enemy.vel.y = 0.0f;
            enemy.leaping = false;
        }
    }
    const bool just_landed_from_leap = was_leaping && !enemy.leaping;

    if (!enemy.alive) {
        enemy.anim = net::NetAnimState::Dead;
        return;
    }

    const EnemyDef* edef = registry_.find_enemy(enemy.def_id);
    if (!edef) return;

    const bool stunned = (enemy.smoke_stun_timer > 0.0f);
    const float walk_spd = edef->walk_speed * enemy.speed_mult * (stunned ? 0.65f : 1.0f);
    const float run_spd = stunned ? walk_spd : (edef->run_speed * enemy.speed_mult);
    const float depth_ratio = registry_.gameplay_config().depth_speed_ratio;
    const float dmg = edef->damage * enemy.damage_mult;

    // 1. Jumper maintaining an active pin on a soldier
    if (enemy.pinning_target_id != 0) {
        auto* victim = find_actor_by_id(enemy.pinning_target_id);
        if (!victim || !victim->alive) {
            release_pin_from_jumper(enemy);
        } else {
            enemy.pos.x = victim->pos.x + (enemy.facing_right ? -14.0f : 14.0f);
            enemy.pos.y = victim->pos.y;
            enemy.anim = net::NetAnimState::Melee;
            const float pin_dps = enemy_param(*edef, "pin_dps", 12.0f) * enemy.damage_mult;
            apply_damage_to_soldier(*victim, pin_dps * dt);
            return;
        }
    }

    if (enemy.action_lock_timer > 0.0f) {
        return;
    }

    SimActor* target = find_nearest_soldier(enemy, false);
    if (!target) {
        enemy.anim = net::NetAnimState::Idle;
        return;
    }

    const float dx = target->pos.x - enemy.pos.x;
    const float dy = target->pos.y - enemy.pos.y;
    const float abs_dx = std::abs(dx);
    const float abs_dy = std::abs(dy);
    const bool depth_aligned = enemy.footprint().aligned_in_depth(target->footprint());

    // 2. Airborne Jumper landing impact check
    if (edef->behavior_profile == "leap_pinner" && (enemy.leaping || just_landed_from_leap)) {
        if (enemy.leaping) {
            enemy.anim = net::NetAnimState::Jump;
        }
        const bool descending_or_landed = just_landed_from_leap || (enemy.vel.z <= 0.0f && enemy.pos.z < 55.0f);
        if (descending_or_landed && abs_dx <= 58.0f && abs_dy <= 38.0f && target->alive) {
            enemy.leaping = false;
            enemy.pos.z = 0.0f;
            enemy.vel = {};
            apply_damage_to_soldier(*target, dmg);
            if (target->alive && count_upright_soldiers() >= 2 && target->pinned_by_entity_id == 0) {
                enemy.pinning_target_id = target->entity_id;
                target->pinned_by_entity_id = enemy.entity_id;
                pending_events_.push_back({net::CombatEventKind::PinStart, target->pos, 0.0f, 44.0f, 0});
            }
            return;
        }
        if (enemy.leaping) {
            return;
        }
    }

    // 3. Witch passive / startled scream behavior
    if (edef->behavior_profile == "scream_summoner") {
        const float startle_r = enemy_param(*edef, "startle_radius", 170.0f);
        if (!enemy.alerted) {
            if (abs_dx <= startle_r && abs_dy <= 95.0f) {
                enemy.alerted = true;
                enemy.special_cooldown = 0.0f;
            } else {
                enemy.anim = net::NetAnimState::Idle;
                return;
            }
        }
        if (enemy.special_cooldown <= 0.0f) {
            enemy.special_cooldown = enemy_param(*edef, "scream_cooldown_sec", 14.0f);
            enemy.action_lock_timer = 0.75f;
            enemy.anim = net::NetAnimState::Scream;
            pending_events_.push_back({net::CombatEventKind::WitchScream, enemy.pos, 0.0f, 220.0f, 0});
            if (director_) {
                const int horde_n = static_cast<int>(enemy_param(*edef, "scream_horde_size", 6.0f));
                auto horde = director_->trigger_witch_horde(horde_n, collect_telemetry());
                deferred_spawns_.insert(deferred_spawns_.end(), horde.begin(), horde.end());
            }
            return;
        }
    }

    // Sight acquisition for non-Witch infected
    if (!enemy.alerted) {
        if (abs_dx <= edef->sight_radius) {
            enemy.alerted = true;
        } else {
            // Calm street patrol (reverse direction if blocked by an obstacle)
            const float offset = enemy.pos.x - enemy.patrol_origin_x;
            if (offset > 120.0f) enemy.facing_right = false;
            if (offset < -120.0f) enemy.facing_right = true;
            const float before_x = enemy.pos.x;
            move_actor_with_collisions(enemy, (enemy.facing_right ? 1.0f : -1.0f) * walk_spd * 0.5f * dt, 0.0f);
            if (std::abs(enemy.pos.x - before_x) < 0.05f) {
                enemy.facing_right = !enemy.facing_right;
            }
            enemy.anim = net::NetAnimState::Walk;
            return;
        }
    }

    enemy.facing_right = (dx >= 0.0f);

    // 4. Jumper crouch telegraph -> parabolic leap (supports diagonal side-lane pounces)
    if (edef->behavior_profile == "leap_pinner") {
        if (enemy.telegraph_timer > 0.0f) {
            enemy.telegraph_timer -= dt;
            enemy.anim = net::NetAnimState::CrouchTelegraph;
            if (enemy.telegraph_timer <= 0.0f && !stunned) {
                const float leap_z = enemy_param(*edef, "leap_velocity_z", 430.0f);
                const float air_time = std::max(0.35f, (2.0f * leap_z) / kGravityZ);
                const float effective_air_t = std::max(0.25f, (1.0f - std::exp(-1.4f * air_time)) / 1.4f);
                enemy.leaping = true;
                enemy.vel.z = leap_z;
                enemy.vel.x = std::clamp(dx / effective_air_t, -820.0f, 820.0f);
                enemy.vel.y = std::clamp(dy / effective_air_t, -390.0f, 390.0f);
                enemy.special_cooldown = enemy_param(*edef, "leap_cooldown_sec", 3.5f);
                enemy.anim = net::NetAnimState::Jump;
            }
            return;
        }
        const float dist_2d = std::hypot(dx, dy);
        if (!stunned && enemy.special_cooldown <= 0.0f && dist_2d >= 75.0f && abs_dx <= edef->attack_range &&
            abs_dy <= 185.0f) {
            enemy.telegraph_timer = enemy_param(*edef, "crouch_telegraph_sec", 0.40f);
            enemy.anim = net::NetAnimState::CrouchTelegraph;
            return;
        }
    }

    // 5. Spear frontal Protect guard & telegraphed lunge charge
    if (edef->behavior_profile == "frontal_guard_charger") {
        if (enemy.telegraph_timer > 0.0f) {
            enemy.telegraph_timer -= dt;
            enemy.guarding = true;
            enemy.anim = net::NetAnimState::Protect;
            if (enemy.telegraph_timer <= 0.0f) {
                enemy.guarding = false;
                enemy.charge_timer = 0.55f;
                enemy.special_cooldown = enemy_param(*edef, "charge_cooldown_sec", 6.0f);
            }
            return;
        }
        if (enemy.charge_timer > 0.0f) {
            enemy.charge_timer -= dt;
            enemy.guarding = false;
            const float dir = enemy.facing_right ? 1.0f : -1.0f;
            const float before_x = enemy.pos.x;
            move_actor_with_collisions(enemy, dir * run_spd * 1.45f * dt, 0.0f);
            if (std::abs(enemy.pos.x - before_x) < 0.05f) {
                // Stop charging if we slammed into an obstacle so normal steering can route around it
                enemy.charge_timer = 0.0f;
            }
            enemy.anim = net::NetAnimState::Run;
            if (abs_dx <= edef->attack_range && depth_aligned && enemy.attack_cooldown <= 0.0f) {
                enemy.attack_cooldown = 0.9f;
                enemy.charge_timer = 0.0f;
                enemy.anim = net::NetAnimState::Melee;
                apply_damage_to_soldier(*target, dmg * 1.35f);
            }
            return;
        }
        if (!stunned && enemy.special_cooldown <= 0.0f && abs_dx >= 95.0f && abs_dx <= 210.0f && depth_aligned) {
            enemy.telegraph_timer = enemy_param(*edef, "charge_telegraph_sec", 0.55f);
            enemy.guarding = true;
            enemy.anim = net::NetAnimState::Protect;
            return;
        }
        // Hold frontal guard when advancing at mid-range
        enemy.guarding = (abs_dx > edef->attack_range && abs_dx < 420.0f && depth_aligned);
    }

    // 6. Venom close spray & long-range arcing acid spit
    if (edef->behavior_profile == "corrosive_spitter") {
        const float spray_range = enemy_param(*edef, "spray_range", 140.0f);
        if (abs_dx <= spray_range && depth_aligned) {
            enemy.anim = net::NetAnimState::Spray;
            const float spray_dps = enemy_param(*edef, "spray_dps", 18.0f) * enemy.damage_mult;
            const float dir = enemy.facing_right ? 1.0f : -1.0f;
            for (auto& s : actors_) {
                if (s.kind != net::NetEntityKind::Soldier || !s.alive) continue;
                const float sdx = (s.pos.x - enemy.pos.x) * dir;
                if (sdx >= 0.0f && sdx <= spray_range && enemy.footprint().aligned_in_depth(s.footprint())) {
                    apply_damage_to_soldier(s, spray_dps * dt);
                }
            }
            if (enemy.attack_cooldown <= 0.0f) {
                enemy.attack_cooldown = 0.35f;
                pending_events_.push_back({net::CombatEventKind::VenomSpray,
                                           Vec3{enemy.pos.x + dir * 28.0f, enemy.pos.y, 58.0f},
                                           enemy.pos.x + dir * spray_range, 24.0f, 0});
            }
            return;
        }

        if (!stunned && enemy.special_cooldown <= 0.0f && abs_dx > spray_range && abs_dx <= edef->attack_range) {
            enemy.special_cooldown = enemy_param(*edef, "spit_cooldown_sec", 5.0f);
            enemy.action_lock_timer = 0.45f;
            enemy.anim = net::NetAnimState::Melee;

            const float vz = 340.0f;
            const float flight_t = (2.0f * vz) / kGravityZ;
            SimProjectile ball;
            ball.proj_id = next_proj_id_++;
            ball.kind = net::NetProjectileKind::VenomBall;
            ball.pos = Vec3{enemy.pos.x, enemy.pos.y, 60.0f};
            ball.vel = Vec3{dx / flight_t, dy / flight_t, vz};
            ball.blast_rx = enemy_param(*edef, "puddle_radius_x", 68.0f);
            ball.blast_ry = enemy_param(*edef, "puddle_radius_y", 34.0f);
            ball.damage = dmg * 0.5f;
            ball.hazard_duration = enemy_param(*edef, "puddle_duration_sec", 6.0f);
            ball.hazard_dps = enemy_param(*edef, "puddle_dps", 12.0f) * enemy.damage_mult;
            projectiles_.push_back(ball);
            return;
        }
    }

    // Standard melee attack when in footprint edge-to-edge reach & depth contact
    const bool uses_ranged_attack_range =
        (edef->behavior_profile == "leap_pinner" || edef->behavior_profile == "corrosive_spitter");
    const float reach_bonus = uses_ranged_attack_range ? 26.0f : std::max(18.0f, edef->attack_range * 0.55f);
    const float melee_reach = enemy.half_w + target->half_w + reach_bonus;
    const bool melee_depth_ok = depth_aligned || (abs_dy <= (enemy.half_d + target->half_d + 8.0f));
    if (abs_dx <= melee_reach && melee_depth_ok) {
        enemy.guarding = false;
        if (enemy.attack_cooldown <= 0.0f) {
            enemy.attack_cooldown = 1.05f;
            enemy.action_lock_timer = 0.35f;
            enemy.anim = net::NetAnimState::Melee;
            apply_damage_to_soldier(*target, dmg);
        } else {
            enemy.anim = net::NetAnimState::Idle;
        }
        return;
    }

    // Chase target along X & depth Y with role-specific off-lane flanking & obstacle steering
    const float move_spd = (enemy.guarding || stunned) ? walk_spd : run_spd;
    float chase_dx = (abs_dx > melee_reach * 0.65f) ? dx : 0.0f;
    float desired_y = target->pos.y;

    if (edef->behavior_profile == "leap_pinner") {
        if (abs_dx <= 95.0f && enemy.special_cooldown > 1.5f) {
            desired_y = target->pos.y;
            chase_dx = (abs_dx > 42.0f) ? dx : 0.0f;
        } else {
            desired_y = pick_offlane_y(target->pos.y, enemy.flank_y_offset);
            if (enemy.special_cooldown > 0.0f && abs_dx < 150.0f) {
                chase_dx = 0.0f;
            }
        }
    } else if (edef->behavior_profile == "corrosive_spitter") {
        const float spray_range = enemy_param(*edef, "spray_range", 140.0f);
        if (abs_dx > spray_range) {
            desired_y = pick_offlane_y(target->pos.y, enemy.flank_y_offset);
            if (abs_dx <= 360.0f && abs_dx >= 210.0f) {
                chase_dx = 0.0f;
            } else if (abs_dx < 210.0f && enemy.special_cooldown > 0.0f) {
                chase_dx = -dx * 0.5f;
            }
        }
    } else if (edef->behavior_profile == "scream_summoner") {
        if (abs_dx > 130.0f) {
            const float offlane_y = pick_offlane_y(target->pos.y, enemy.flank_y_offset);
            const float flank_weight = std::clamp((abs_dx - 110.0f) / 110.0f, 0.0f, 1.0f);
            desired_y = target->pos.y + (offlane_y - target->pos.y) * flank_weight;
        }
    } else if (edef->behavior_profile == "frontal_guard_charger") {
        if (abs_dx > 260.0f) {
            const float flank_weight = std::clamp((abs_dx - 260.0f) / 140.0f, 0.0f, 1.0f);
            desired_y = std::clamp(target->pos.y + enemy.flank_y_offset * flank_weight, active_map_.road_y_min,
                                   active_map_.road_y_max);
        }
    } else {
        const float flank_weight = std::clamp((abs_dx - 95.0f) / 140.0f, 0.0f, 1.0f);
        desired_y = std::clamp(target->pos.y + enemy.flank_y_offset * flank_weight, active_map_.road_y_min,
                               active_map_.road_y_max);
    }

    const float dy_desired = desired_y - enemy.pos.y;
    const float chase_dy = (std::abs(dy_desired) > 6.0f) ? dy_desired : 0.0f;
    float steer_mx = 0.0f;
    float steer_my = 0.0f;
    compute_ai_steering(enemy, chase_dx, chase_dy, move_spd, dt, depth_ratio, steer_mx, steer_my);

    const Vec3 before_pos = enemy.pos;
    move_actor_with_collisions(enemy, steer_mx * move_spd * dt, steer_my * move_spd * depth_ratio * dt);

    const bool actually_moved =
        (std::abs(enemy.pos.x - before_pos.x) > 0.05f || std::abs(enemy.pos.y - before_pos.y) > 0.05f);

    if (enemy.guarding) {
        enemy.anim = net::NetAnimState::Protect;
    } else if (!actually_moved) {
        enemy.anim = net::NetAnimState::Idle;
    } else {
        enemy.anim = (move_spd > walk_spd * 1.15f) ? net::NetAnimState::Run : net::NetAnimState::Walk;
    }
}

void MatchRoom::cleanup_expired_corpses(float dt) {
    constexpr float kCorpseLifetimeSec = 12.0f;
    constexpr std::size_t kMaxDeadEnemyCorpses = 32;

    std::size_t dead_enemies = 0;
    for (auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Enemy && !a.alive) {
            a.corpse_timer += dt;
            ++dead_enemies;
        }
    }

    std::erase_if(actors_, [&](const SimActor& a) {
        return a.kind == net::NetEntityKind::Enemy && !a.alive && a.corpse_timer >= kCorpseLifetimeSec;
    });

    if (dead_enemies > kMaxDeadEnemyCorpses) {
        std::size_t remaining_dead = 0;
        for (const auto& a : actors_) {
            if (a.kind == net::NetEntityKind::Enemy && !a.alive) ++remaining_dead;
        }
        // Evict oldest enemy corpses first so snapshots stay compact well below the 512-entity cap
        while (remaining_dead > kMaxDeadEnemyCorpses) {
            auto oldest = actors_.end();
            for (auto it = actors_.begin(); it != actors_.end(); ++it) {
                if (it->kind == net::NetEntityKind::Enemy && !it->alive) {
                    if (oldest == actors_.end() || it->corpse_timer > oldest->corpse_timer) {
                        oldest = it;
                    }
                }
            }
            if (oldest == actors_.end()) break;
            actors_.erase(oldest);
            --remaining_dead;
        }
    }
}

void MatchRoom::update_hazards(float dt) {
    for (auto it = hazards_.begin(); it != hazards_.end();) {
        it->remaining_sec -= dt;
        if (it->remaining_sec <= 0.0f) {
            it = hazards_.erase(it);
            continue;
        }

        for (auto& actor : actors_) {
            if (!actor.alive) continue;
            if (!actor.footprint().within_elliptical_aoe(it->x, it->y, it->radius_x, it->radius_y)) {
                continue;
            }
            if (it->kind == net::NetHazardKind::SmokeCloud && actor.kind == net::NetEntityKind::Enemy) {
                actor.smoke_stun_timer = std::max(actor.smoke_stun_timer, 1.5f);
            } else if (it->kind == net::NetHazardKind::AcidPuddle && actor.kind == net::NetEntityKind::Soldier &&
                       actor.pos.z <= 8.0f) {
                apply_damage_to_soldier(actor, it->dps * dt);
            }
        }
        ++it;
    }
}

void MatchRoom::detonate_projectile(const SimProjectile& proj) {
    if (proj.kind == net::NetProjectileKind::SmokeGrenade) {
        spawn_hazard_zone(net::NetHazardKind::SmokeCloud, proj.pos.x, proj.pos.y, proj.blast_rx, proj.blast_ry,
                          proj.hazard_duration > 0.0f ? proj.hazard_duration : 8.0f, 0.0f);
        pending_events_.push_back(
            {net::CombatEventKind::SmokePop, Vec3{proj.pos.x, proj.pos.y, 16.0f}, 0.0f, proj.blast_rx, 0});
        return;
    }

    if (proj.kind == net::NetProjectileKind::VenomBall) {
        spawn_hazard_zone(net::NetHazardKind::AcidPuddle, proj.pos.x, proj.pos.y, proj.blast_rx, proj.blast_ry,
                          proj.hazard_duration > 0.0f ? proj.hazard_duration : 6.0f, proj.hazard_dps);
        for (auto& actor : actors_) {
            if (actor.kind == net::NetEntityKind::Soldier && actor.alive &&
                actor.footprint().within_elliptical_aoe(proj.pos.x, proj.pos.y, proj.blast_rx, proj.blast_ry)) {
                apply_damage_to_soldier(actor, proj.damage);
            }
        }
        pending_events_.push_back(
            {net::CombatEventKind::Explosion, Vec3{proj.pos.x, proj.pos.y, 16.0f}, 0.0f, proj.blast_rx, 2});
        return;
    }

    pending_events_.push_back(
        {net::CombatEventKind::Explosion, Vec3{proj.pos.x, proj.pos.y, 26.0f}, 0.0f, proj.blast_rx,
         proj.kind == net::NetProjectileKind::AirstrikeBomb ? std::uint8_t{1} : std::uint8_t{0}});

    const float ff_mult = registry_.gameplay_config().friendly_fire_grenade_multiplier;
    for (auto& actor : actors_) {
        if (!actor.alive) continue;
        if (!actor.footprint().within_elliptical_aoe(proj.pos.x, proj.pos.y, proj.blast_rx, proj.blast_ry)) continue;

        if (actor.kind == net::NetEntityKind::Soldier) {
            apply_damage_to_soldier(actor, proj.damage * ff_mult);
        } else {
            const float push_dir = (actor.pos.x >= proj.pos.x) ? 1.0f : -1.0f;
            apply_damage_to_enemy(actor, proj.damage, push_dir * 280.0f, 260.0f, proj.pos.x > actor.pos.x, true, true);
        }
    }
}

void MatchRoom::check_match_end() {
    if (match_over_) return;

    int living_soldiers = 0;
    int upright_soldiers = 0;
    int living_human_soldiers = 0;
    int living_enemies = 0;
    for (const auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier && a.alive) {
            ++living_soldiers;
            if (!a.downed) ++upright_soldiers;
            if (!a.is_bot) ++living_human_soldiers;
        } else if (a.kind == net::NetEntityKind::Enemy && a.alive) {
            ++living_enemies;
        }
    }

    if (living_soldiers == 0 || upright_soldiers == 0 || living_human_soldiers == 0) {
        match_over_ = true;
        victory_ = false;
        return;
    }

    if (mode_ == net::GameMode::ClearTheZone && living_enemies == 0 && server_tick_ > 5) {
        match_over_ = true;
        victory_ = true;
    }
}

void MatchRoom::apply_soldier_motion(SimActor& actor, float mx, float my, bool sprinting, float dt,
                                     float depth_ratio) {
    mx = std::clamp(mx, -1.0f, 1.0f);
    my = std::clamp(my, -1.0f, 1.0f);
    const bool moving = (actor.pinned_by_entity_id == 0) && (std::abs(mx) > 0.05f || std::abs(my) > 0.05f);
    if (moving) {
        const float len = std::hypot(mx, my);
        if (len > 1.0f) {
            mx /= len;
            my /= len;
        }
        if (mx > 0.05f) actor.facing_right = true;
        if (mx < -0.05f) actor.facing_right = false;

        const float base_spd = sprinting ? actor.stats.evaluate(StatId::SprintSpeed)
                                         : actor.stats.evaluate(StatId::WalkSpeed);
        const float speed = actor.downed ? (base_spd * 0.25f) : base_spd;
        move_actor_with_collisions(actor, mx * speed * dt, my * speed * depth_ratio * dt);
    }

    if (actor.action_lock_timer <= 0.0f) {
        if (actor.downed || actor.pinned_by_entity_id != 0) {
            actor.anim = net::NetAnimState::Hurt;
        } else {
            actor.anim = moving ? (sprinting ? net::NetAnimState::Run : net::NetAnimState::Walk)
                                : net::NetAnimState::Idle;
        }
    }
}

bool MatchRoom::try_bot_smoke_for_revive(SimActor& bot, const SimActor& downed_ally) {
    if (bot.downed || bot.pinned_by_entity_id != 0 || bot.smoke_grenades <= 0 || bot.skill_cooldown > 0.0f ||
        bot.bot_ability_cooldown > 0.0f || bot.action_lock_timer > 0.0f) {
        return false;
    }

    auto delta_x = [&](float from_x, float to_x) -> float {
        return active_map_.circular_wrap ? wrapped_delta_x(from_x, to_x, active_map_.width) : (to_x - from_x);
    };

    for (const auto& h : hazards_) {
        if (h.kind != net::NetHazardKind::SmokeCloud) continue;
        if (std::abs(delta_x(h.x, downed_ally.pos.x)) <= 160.0f && std::abs(h.y - downed_ally.pos.y) <= 70.0f) {
            return false;
        }
    }

    int nearby_enemies = 0;
    for (const auto& e : actors_) {
        if (e.kind != net::NetEntityKind::Enemy || !e.alive || e.smoke_stun_timer > 0.0f) continue;
        const float edx = delta_x(downed_ally.pos.x, e.pos.x);
        const float edy = e.pos.y - downed_ally.pos.y;
        if (std::hypot(edx, edy) <= 260.0f) {
            ++nearby_enemies;
        }
    }
    if (nearby_enemies < 2) {
        return false;
    }

    const float dx = delta_x(bot.pos.x, downed_ally.pos.x);
    const float dy = downed_ally.pos.y - bot.pos.y;
    const float abs_dx = std::abs(dx);
    if (std::abs(dy) > 55.0f || abs_dx < 160.0f || abs_dx > 460.0f) {
        return false;
    }

    bot.facing_right = (dx >= 0.0f);
    bot.selected_smoke = true;
    handle_soldier_throw(bot, solve_grenade_charge_for_distance(abs_dx));
    bot.bot_ability_cooldown = 10.0f;
    return true;
}

bool MatchRoom::try_bot_use_ability(SimActor& bot, SimActor* primary_target) {
    if (bot.downed || bot.pinned_by_entity_id != 0 || bot.skill_cooldown > 0.0f ||
        bot.bot_ability_cooldown > 0.0f || bot.action_lock_timer > 0.0f) {
        return false;
    }
    const SoldierDef* sdef = registry_.find_soldier(bot.def_id);
    if (!sdef) return false;

    auto delta_x = [&](float from_x, float to_x) -> float {
        return active_map_.circular_wrap ? wrapped_delta_x(from_x, to_x, active_map_.width) : (to_x - from_x);
    };

    if (sdef->signature_skill_id == "airstrike") {
        struct DropZone {
            float x = 0.0f;
            float y = 0.0f;
        };
        std::vector<DropZone> zones;
        zones.reserve(6);
        for (int i = 0; i < 6; ++i) {
            const float drop_x = std::clamp(bot.pos.x - 750.0f + static_cast<float>(i) * 300.0f,
                                            100.0f, active_map_.width - 100.0f);
            if (std::abs(drop_x - bot.pos.x) < 175.0f) continue;
            const float drop_y = active_map_.road_y_min +
                                 (active_map_.road_y_max - active_map_.road_y_min) *
                                     (0.2f + 0.65f * static_cast<float>((i * 41) % 100) / 100.0f);
            zones.push_back({drop_x, drop_y});
        }
        if (zones.empty()) return false;

        // Friendly-fire safety: never call airstrike if any alive soldier is in a bomb's padded blast zone
        for (const auto& s : actors_) {
            if (s.kind != net::NetEntityKind::Soldier || !s.alive) continue;
            for (const auto& z : zones) {
                if (s.footprint().within_elliptical_aoe(z.x, z.y, 205.0f, 88.0f)) {
                    return false;
                }
            }
        }

        int hit_enemies = 0;
        for (const auto& e : actors_) {
            if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
            for (const auto& z : zones) {
                if (e.footprint().within_elliptical_aoe(z.x, z.y, 220.0f, 90.0f)) {
                    ++hit_enemies;
                    break;
                }
            }
        }
        if (hit_enemies > 12) {
            handle_soldier_throw(bot, 0.5f);
            bot.bot_ability_cooldown = 14.0f;
            return true;
        }
        return false;
    }

    if (sdef->signature_skill_id == "grenade_kit") {
        auto eval_cluster = [&](const SimActor& anchor, float rx, float ry, bool ignore_stunned,
                                float& out_charge, float& out_dx, int& out_count, bool& out_special) {
            const float dx = delta_x(bot.pos.x, anchor.pos.x);
            const float abs_dx = std::abs(dx);
            const float dy = std::abs(anchor.pos.y - bot.pos.y);
            if (abs_dx < 185.0f || abs_dx > 650.0f || dy > std::min(ry, 85.0f)) {
                out_count = 0;
                return false;
            }
            const float charge = solve_grenade_charge_for_distance(abs_dx);
            const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
            float land_x = bot.pos.x + dir * estimate_grenade_distance(charge);
            if (active_map_.circular_wrap) {
                land_x = wrap_x(land_x, active_map_.width);
            }
            const float land_y = bot.pos.y;

            int count = 0;
            bool special = false;
            for (const auto& e : actors_) {
                if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
                if (ignore_stunned && e.smoke_stun_timer > 0.0f) continue;
                const float ex = bot.pos.x + delta_x(bot.pos.x, e.pos.x);
                const float local_land_x = bot.pos.x + delta_x(bot.pos.x, land_x);
                const float ndx = (ex - local_land_x) / rx;
                const float ndy = (e.pos.y - land_y) / ry;
                if (ndx * ndx + ndy * ndy <= 1.0f) {
                    ++count;
                    const EnemyDef* edef = registry_.find_enemy(e.def_id);
                    if (edef && edef->is_special) {
                        special = true;
                    }
                }
            }
            out_charge = charge;
            out_dx = dx;
            out_count = count;
            out_special = special;
            return true;
        };

        // 1. Offensive Frag Grenade on enemy clusters (with friendly-fire check)
        if (bot.frag_grenades > 0) {
            float best_charge = 0.0f;
            float best_dx = 0.0f;
            int best_score = 0;

            auto try_frag_anchor = [&](const SimActor& anchor) {
                float charge = 0.0f;
                float dx = 0.0f;
                int count = 0;
                bool special = false;
                if (!eval_cluster(anchor, 220.0f, 95.0f, false, charge, dx, count, special)) return;
                if (count <= 5) return;

                const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
                const float local_land_x = bot.pos.x + dir * estimate_grenade_distance(charge);
                for (const auto& s : actors_) {
                    if (s.kind != net::NetEntityKind::Soldier || !s.alive) continue;
                    const float sx = bot.pos.x + delta_x(bot.pos.x, s.pos.x);
                    const float ndx = (sx - local_land_x) / 255.0f;
                    const float ndy = (s.pos.y - bot.pos.y) / 112.0f;
                    if (ndx * ndx + ndy * ndy <= 1.0f) {
                        return; // Abort if any teammate is near blast radius
                    }
                }

                const int score = count + (special ? 2 : 0);
                if (score > best_score) {
                    best_score = score;
                    best_charge = charge;
                    best_dx = dx;
                }
            };

            if (primary_target && primary_target->alive) {
                try_frag_anchor(*primary_target);
            }
            if (best_score == 0) {
                for (const auto& e : actors_) {
                    if (e.kind == net::NetEntityKind::Enemy && e.alive) {
                        try_frag_anchor(e);
                    }
                }
            }

            if (best_score > 0) {
                bot.facing_right = (best_dx >= 0.0f);
                bot.selected_smoke = false;
                handle_soldier_throw(bot, best_charge);
                bot.bot_ability_cooldown = 9.0f;
                return true;
            }
        }

        // 2. Defensive Smoke Grenade on dense approaching clusters (zero friendly fire)
        if (bot.smoke_grenades > 0) {
            for (const auto& e : actors_) {
                if (e.kind != net::NetEntityKind::Enemy || !e.alive || e.smoke_stun_timer > 0.0f) continue;
                const float abs_dx = std::abs(delta_x(bot.pos.x, e.pos.x));
                if (abs_dx > 450.0f) continue;
                float charge = 0.0f;
                float dx = 0.0f;
                int count = 0;
                bool special = false;
                if (!eval_cluster(e, 185.0f, 75.0f, true, charge, dx, count, special)) continue;
                if (count < 3) continue;

                const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
                float land_x = bot.pos.x + dir * estimate_grenade_distance(charge);
                if (active_map_.circular_wrap) {
                    land_x = wrap_x(land_x, active_map_.width);
                }
                bool already_smoked = false;
                for (const auto& h : hazards_) {
                    if (h.kind == net::NetHazardKind::SmokeCloud &&
                        std::abs(delta_x(h.x, land_x)) <= 160.0f && std::abs(h.y - bot.pos.y) <= 70.0f) {
                        already_smoked = true;
                        break;
                    }
                }
                if (already_smoked) continue;

                bot.facing_right = (dx >= 0.0f);
                bot.selected_smoke = true;
                handle_soldier_throw(bot, charge);
                bot.bot_ability_cooldown = 10.0f;
                return true;
            }
        }
    }

    return false;
}

void MatchRoom::update_bot_ai(SimActor& bot, float dt, float depth_ratio) {
    bot.bot_ability_cooldown = std::max(0.0f, bot.bot_ability_cooldown - dt);

    auto delta_x = [&](float from_x, float to_x) -> float {
        return active_map_.circular_wrap ? wrapped_delta_x(from_x, to_x, active_map_.width) : (to_x - from_x);
    };

    // 1. Find leader: host's soldier if alive, else nearest alive human soldier
    SimActor* leader = nullptr;
    float best_leader_d2 = 1e18f;
    for (auto& a : actors_) {
        if (a.kind != net::NetEntityKind::Soldier || !a.alive || a.is_bot) continue;
        if (a.owner_player_id == host_player_id_) {
            leader = &a;
            break;
        }
        const float dx = delta_x(bot.pos.x, a.pos.x);
        const float dy = a.pos.y - bot.pos.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_leader_d2) {
            best_leader_d2 = d2;
            leader = &a;
        }
    }

    if (!leader) {
        apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
        return;
    }

    if (bot.pinned_by_entity_id != 0) {
        if (bot.action_lock_timer <= 0.0f) {
            bot.anim = net::NetAnimState::Hurt;
        }
        return;
    }

    // 2. Compute 0-based index among living bots for clean formation fan-out
    int bot_index = 0;
    for (const auto& a : actors_) {
        if (&a == &bot) break;
        if (a.kind == net::NetEntityKind::Soldier && a.is_bot && a.alive) {
            ++bot_index;
        }
    }

    const float facing_dir = leader->facing_right ? 1.0f : -1.0f;
    float follow_x = leader->pos.x - facing_dir * (90.0f + 60.0f * static_cast<float>(bot_index));
    if (active_map_.circular_wrap) {
        follow_x = wrap_x(follow_x, active_map_.width);
    } else {
        follow_x = std::clamp(follow_x, 64.0f, std::max(64.0f, active_map_.width - 64.0f));
    }
    float follow_y =
        std::clamp(leader->pos.y + ((bot_index % 2 == 0) ? -30.0f : 30.0f), active_map_.road_y_min, active_map_.road_y_max);
    if (collides_any_obstacle(FootprintBox{Vec3{follow_x, follow_y, 0.0f}, bot.half_w, bot.half_d, bot.height})) {
        const Vec3 clear_follow = find_clear_spawn(Vec3{follow_x, follow_y, 0.0f}, bot.half_w, bot.half_d, bot.height);
        follow_x = clear_follow.x;
        follow_y = clear_follow.y;
    }

    const float dx_leader = delta_x(bot.pos.x, leader->pos.x);
    const float dy_leader = leader->pos.y - bot.pos.y;
    const float dist_to_leader = std::hypot(dx_leader, dy_leader);

    // 3. Threat detection (retarget ~every 0.25s or when target is missing/dead/out of range)
    const WeaponDef* wdef = active_weapon_for(bot);
    const float max_engage_x = wdef ? std::min(wdef->max_range, 520.0f) : 400.0f;

    bot.bot_think_timer -= dt;
    SimActor* target = (bot.bot_target_id != 0) ? find_actor_by_id(bot.bot_target_id) : nullptr;
    if (target && (target->kind != net::NetEntityKind::Enemy || !target->alive ||
                   std::abs(delta_x(bot.pos.x, target->pos.x)) > max_engage_x ||
                   std::abs(target->pos.y - bot.pos.y) > 120.0f)) {
        target = nullptr;
        bot.bot_target_id = 0;
    }

    if (!target || bot.bot_think_timer <= 0.0f) {
        bot.bot_think_timer = 0.25f;
        SimActor* best = nullptr;
        float best_dist_sq = 1e18f;
        for (auto& e : actors_) {
            if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
            const float edx = delta_x(bot.pos.x, e.pos.x);
            const float edy = e.pos.y - bot.pos.y;
            if (std::abs(edx) <= max_engage_x && std::abs(edy) <= 120.0f) {
                const float d2 = edx * edx + edy * edy;
                if (d2 < best_dist_sq) {
                    best_dist_sq = d2;
                    best = &e;
                }
            }
        }
        target = best;
        bot.bot_target_id = target ? target->entity_id : 0;
    }

    // 4. Downed Last Stand: shoot aligned threat with sidearm, no movement
    if (bot.downed) {
        if (target) {
            const float dx_enemy = delta_x(bot.pos.x, target->pos.x);
            bot.facing_right = (dx_enemy >= 0.0f);
            const bool aligned = bot.footprint().aligned_in_depth(target->footprint()) ||
                                 bot.footprint().aligned_for_headshot(target->footprint());
            if (aligned) {
                handle_soldier_shoot(bot);
            }
        }
        if (bot.action_lock_timer <= 0.0f) {
            bot.anim = net::NetAnimState::Hurt;
        }
        return;
    }

    const float dx_follow = delta_x(bot.pos.x, follow_x);
    const float dy_follow = follow_y - bot.pos.y;

    const float walk_spd = bot.stats.evaluate(StatId::WalkSpeed);
    const float sprint_spd = bot.stats.evaluate(StatId::SprintSpeed);

    // Self-heal when carrying medical supplies and injured or near permanent death
    if (bot.consumable == net::NetConsumableKind::Medkit &&
        (bot.health < bot.max_health * 0.45f || (bot.downs_count >= 2 && bot.health < bot.max_health))) {
        handle_soldier_heal_self(bot);
    } else if (bot.consumable == net::NetConsumableKind::PainPills &&
               (bot.health + bot.temp_health < bot.max_health * 0.55f)) {
        handle_soldier_heal_self(bot);
    }

    // Priority 1: Rescue any pinned teammate (human first, then nearest)
    SimActor* pinner = nullptr;
    float best_pin_score = 1e18f;
    for (auto& ally : actors_) {
        if (ally.kind != net::NetEntityKind::Soldier || !ally.alive || ally.entity_id == bot.entity_id) continue;
        if (ally.pinned_by_entity_id == 0) continue;
        SimActor* candidate_pinner = find_actor_by_id(ally.pinned_by_entity_id);
        if (!candidate_pinner || !candidate_pinner->alive) continue;
        const float d = std::hypot(delta_x(bot.pos.x, candidate_pinner->pos.x), candidate_pinner->pos.y - bot.pos.y);
        const float score = d - (ally.is_bot ? 0.0f : 5000.0f);
        if (score < best_pin_score) {
            best_pin_score = score;
            pinner = candidate_pinner;
        }
    }
    const bool rescuing_pin = (pinner != nullptr);
    if (rescuing_pin) {
        target = pinner;
        bot.bot_target_id = pinner->entity_id;
        const float dx_pin = delta_x(bot.pos.x, pinner->pos.x);
        const float dy_pin = pinner->pos.y - bot.pos.y;
        bot.facing_right = (dx_pin >= 0.0f);
        if (std::abs(dx_pin) <= 135.0f && std::abs(dy_pin) <= 48.0f && bot.shove_cooldown <= 0.0f) {
            handle_soldier_shove(bot);
            apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
            return;
        }
        if (std::abs(dx_pin) > max_engage_x) {
            float mx = 0.0f;
            float my = 0.0f;
            compute_ai_steering(bot, dx_pin, dy_pin, sprint_spd, dt, depth_ratio, mx, my);
            apply_soldier_motion(bot, mx, my, true, dt, depth_ratio);
            return;
        }
    }

    // Priority 2: Revive downed teammate (only the closest upright unpinned bot responds)
    if (!rescuing_pin) {
        SimActor* revive_ally = nullptr;
        float best_revive_score = 1e18f;
        for (auto& ally : actors_) {
            if (ally.kind != net::NetEntityKind::Soldier || !ally.alive || !ally.downed ||
                ally.entity_id == bot.entity_id) {
                continue;
            }
            if (ally.being_revived_this_tick) continue;

            const float my_dist = std::hypot(delta_x(bot.pos.x, ally.pos.x), ally.pos.y - bot.pos.y);
            bool another_bot_closer = false;
            for (const auto& other : actors_) {
                if (other.kind != net::NetEntityKind::Soldier || !other.is_bot || !other.alive || other.downed ||
                    other.pinned_by_entity_id != 0 || other.entity_id == bot.entity_id) {
                    continue;
                }
                const float other_dist = std::hypot(delta_x(other.pos.x, ally.pos.x), ally.pos.y - other.pos.y);
                if (other_dist + 1.0f < my_dist ||
                    (std::abs(other_dist - my_dist) <= 1.0f && other.entity_id < bot.entity_id)) {
                    another_bot_closer = true;
                    break;
                }
            }
            if (another_bot_closer) continue;

            const float urgency = ally.bleedout_timer - (ally.is_bot ? 0.0f : 100.0f);
            if (urgency < best_revive_score) {
                best_revive_score = urgency;
                revive_ally = &ally;
            }
        }

        if (revive_ally) {
            if (try_bot_smoke_for_revive(bot, *revive_ally)) {
                apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
                return;
            }

            // Shove away enemies crowding the rescuer before channeling
            if (bot.shove_cooldown <= 0.0f) {
                for (const auto& e : actors_) {
                    if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
                    const float edx = delta_x(bot.pos.x, e.pos.x);
                    const float edy = std::abs(e.pos.y - bot.pos.y);
                    if (std::abs(edx) < 85.0f && edy < 42.0f) {
                        bot.facing_right = (edx >= 0.0f);
                        handle_soldier_shove(bot);
                        break;
                    }
                }
            }

            const float dx_ally = delta_x(bot.pos.x, revive_ally->pos.x);
            const float dy_ally = revive_ally->pos.y - bot.pos.y;
            if (std::abs(dx_ally) <= 82.0f && std::abs(dy_ally) <= 38.0f) {
                bot.nav_stuck_timer = 0.0f;
                bot.facing_right = (dx_ally >= 0.0f);
                apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
                handle_soldier_interact(bot, dt);
                return;
            }

            float mx = 0.0f;
            float my = 0.0f;
            compute_ai_steering(bot, (std::abs(dx_ally) > 12.0f) ? dx_ally : 0.0f,
                                (std::abs(dy_ally) > 12.0f) ? dy_ally : 0.0f, sprint_spd, dt, depth_ratio, mx, my);
            const Vec3 before_pos = bot.pos;
            apply_soldier_motion(bot, mx, my, true, dt, depth_ratio);
            const float moved = std::hypot(delta_x(before_pos.x, bot.pos.x), bot.pos.y - before_pos.y);
            if (moved < 0.5f) {
                bot.nav_stuck_timer += dt;
                if (bot.nav_stuck_timer >= 3.0f) {
                    bot.pos = find_clear_spawn(Vec3{revive_ally->pos.x, revive_ally->pos.y, 0.0f}, bot.half_w,
                                               bot.half_d, bot.height);
                    bot.nav_stuck_timer = 0.0f;
                    bot.nav_detour_timer = 0.0f;
                }
            } else {
                bot.nav_stuck_timer = 0.0f;
            }
            return;
        }
    }

    // 5. Rejoin leader if far behind (with obstacle steering + stuck failsafe)
    if (!rescuing_pin && dist_to_leader > 450.0f) {
        float mx = 0.0f;
        float my = 0.0f;
        compute_ai_steering(bot, (std::abs(dx_follow) > 12.0f) ? dx_follow : 0.0f,
                            (std::abs(dy_follow) > 12.0f) ? dy_follow : 0.0f, sprint_spd, dt, depth_ratio, mx, my);
        const Vec3 before_pos = bot.pos;
        apply_soldier_motion(bot, mx, my, true, dt, depth_ratio);
        const float moved = std::hypot(delta_x(before_pos.x, bot.pos.x), bot.pos.y - before_pos.y);
        if (moved < 0.5f) {
            bot.nav_stuck_timer += dt;
            if (bot.nav_stuck_timer >= 3.0f) {
                bot.pos = find_clear_spawn(Vec3{follow_x, follow_y, 0.0f}, bot.half_w, bot.half_d, bot.height);
                bot.nav_stuck_timer = 0.0f;
                bot.nav_detour_timer = 0.0f;
            }
        } else {
            bot.nav_stuck_timer = 0.0f;
        }
        return;
    }

    // 6. Engage nearby threat (and trigger tactical abilities when advantageous)
    if (target) {
        bot.nav_stuck_timer = 0.0f;
        if (!rescuing_pin && try_bot_use_ability(bot, target)) {
            apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
            return;
        }
        const float dx_enemy = delta_x(bot.pos.x, target->pos.x);
        const float dy_enemy = target->pos.y - bot.pos.y;
        bot.facing_right = (dx_enemy >= 0.0f);

        if (std::abs(dx_enemy) < 55.0f && bot.shove_cooldown <= 0.0f) {
            handle_soldier_shove(bot);
        }

        const bool aligned = bot.footprint().aligned_in_depth(target->footprint()) ||
                             bot.footprint().aligned_for_headshot(target->footprint());
        if (aligned) {
            handle_soldier_shoot(bot);
            apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
        } else {
            float mx = 0.0f;
            float my = 0.0f;
            compute_ai_steering(bot, 0.0f, dy_enemy, walk_spd, dt, depth_ratio, mx, my);
            apply_soldier_motion(bot, mx, my, false, dt, depth_ratio);
            bot.facing_right = (dx_enemy >= 0.0f);
        }
        return;
    }

    // Check tactical abilities (e.g. P90 airstrike / long-range frag) even when no close target is in primary range
    if (try_bot_use_ability(bot, nullptr)) {
        apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
        return;
    }

    // 7. Maintain formation around follow point (with obstacle steering)
    if (std::abs(dx_follow) > 40.0f || std::abs(dy_follow) > 20.0f) {
        const bool sprint = (std::abs(dx_follow) > 300.0f);
        float mx = 0.0f;
        float my = 0.0f;
        compute_ai_steering(bot, (std::abs(dx_follow) > 40.0f) ? dx_follow : 0.0f,
                            (std::abs(dy_follow) > 20.0f) ? dy_follow : 0.0f, sprint ? sprint_spd : walk_spd, dt,
                            depth_ratio, mx, my);
        const Vec3 before_pos = bot.pos;
        apply_soldier_motion(bot, mx, my, sprint, dt, depth_ratio);
        const float moved = std::hypot(delta_x(before_pos.x, bot.pos.x), bot.pos.y - before_pos.y);
        bot.nav_stuck_timer = (moved < 0.5f) ? (bot.nav_stuck_timer + dt) : 0.0f;
    } else {
        bot.nav_stuck_timer = 0.0f;
        apply_soldier_motion(bot, 0.0f, 0.0f, false, dt, depth_ratio);
    }
}

void MatchRoom::tick(float dt) {
    if (!started_ || match_over_ || paused_) return;

    ++server_tick_;
    elapsed_sec_ += dt;

    for (const auto& pk : pending_pickups_) {
        if (pk.spawn_at_sec <= elapsed_sec_) {
            spawn_pickup(pk.kind, pk.x, pk.y);
        }
    }
    std::erase_if(pending_pickups_, [this](const PendingPickup& pk) { return pk.spawn_at_sec <= elapsed_sec_; });

    for (auto& a : actors_) {
        a.being_revived_this_tick = false;
    }

    // 1. Update AI Director (+ Survival inter-wave supply drops on entering Relax!)
    if (director_) {
        spawn_from_director(director_->update(dt, collect_telemetry()));
        const net::DirectorPhase cur_phase = director_->phase();
        if (mode_ == net::GameMode::Survival && cur_phase == net::DirectorPhase::Relax &&
            prev_director_phase_ != net::DirectorPhase::Relax) {
            spawn_survival_supply_drop();
        }
        prev_director_phase_ = cur_phase;
    }

    const float depth_ratio = registry_.gameplay_config().depth_speed_ratio;

    // 2. Update soldiers and enemies
    for (std::size_t i = 0; i < actors_.size(); ++i) {
        auto& actor = actors_[i];
        actor.fire_cooldown = std::max(0.0f, actor.fire_cooldown - dt);
        actor.shove_cooldown = std::max(0.0f, actor.shove_cooldown - dt);
        actor.skill_cooldown = std::max(0.0f, actor.skill_cooldown - dt);
        actor.action_lock_timer = std::max(0.0f, actor.action_lock_timer - dt);
        actor.hit_flash = std::max(0.0f, actor.hit_flash - dt * 4.5f);

        if (actor.kind == net::NetEntityKind::Soldier) {
            if (!actor.alive) {
                actor.anim = net::NetAnimState::Dead;
                continue;
            }

            if (actor.temp_health > 0.0f) {
                actor.temp_health = std::max(0.0f, actor.temp_health - 2.5f * dt);
            }

            if (actor.downed) {
                actor.bleedout_timer -= dt;
                if (actor.bleedout_timer <= 0.0f) {
                    release_pin_on_soldier(actor);
                    actor.alive = false;
                    actor.downed = false;
                    actor.health = 0.0f;
                    actor.anim = net::NetAnimState::Dead;
                    continue;
                }
            }

            if (actor.is_bot) {
                update_bot_ai(actor, dt, depth_ratio);
                continue;
            }

            auto inp_it = inputs_.find(actor.owner_player_id);
            if (inp_it == inputs_.end()) continue;

            const net::ClientInputMsg& inp = inp_it->second.latest;
            const std::uint16_t edges = inp_it->second.latched_edges;
            const float throw_charge = inp_it->second.latched_throw_charge;
            inp_it->second.latched_edges = 0;

            const bool sprinting = !actor.downed && ((inp.flags & net::InputFlags::kSprint) != 0);
            const bool shooting = (inp.flags & net::InputFlags::kShoot) != 0;
            const bool shoving = ((inp.flags & net::InputFlags::kShove) != 0) || ((edges & net::InputFlags::kShove) != 0);
            const bool interacting = (inp.flags & net::InputFlags::kInteract) != 0;

            if ((edges & net::InputFlags::kSwitchWeapon) != 0) handle_soldier_switch_weapon(actor);
            if ((edges & net::InputFlags::kCycleGrenade) != 0) handle_soldier_cycle_grenade(actor);
            if ((edges & net::InputFlags::kHealSelf) != 0) handle_soldier_heal_self(actor);
            if ((edges & net::InputFlags::kReload) != 0) handle_soldier_reload(actor);
            if (shoving) handle_soldier_shove(actor);
            if ((edges & net::InputFlags::kThrowRelease) != 0) handle_soldier_throw(actor, throw_charge);
            if (interacting) handle_soldier_interact(actor, dt);
            if (shooting && !sprinting) handle_soldier_shoot(actor);

            apply_soldier_motion(actor, inp.move_x, inp.move_y, sprinting, dt, depth_ratio);
        } else {
            update_enemy_ai(actor, dt);
        }
    }

    // Soft separation between overlapping same-faction AI actors (prevents choke-point gridlock)
    apply_soft_separation(dt);

    // Drain any deferred spawns (e.g. Witch horde screams) safely outside the actor loop
    if (!deferred_spawns_.empty()) {
        spawn_from_director(deferred_spawns_);
        deferred_spawns_.clear();
    }

    // Decay revive progress when no teammate is actively holding E
    for (auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier && a.downed && !a.being_revived_this_tick) {
            a.revive_progress = std::max(0.0f, a.revive_progress - dt * 0.5f);
        }
    }

    // 3. Step projectiles
    for (auto it = projectiles_.begin(); it != projectiles_.end();) {
        it->pos += it->vel * dt;
        it->vel.z -= kGravityZ * dt;
        if (it->pos.z <= 0.0f) {
            it->pos.z = 0.0f;
            detonate_projectile(*it);
            it = projectiles_.erase(it);
        } else {
            ++it;
        }
    }

    // 4. Update ground hazard zones (Smoke Clouds & Acid Puddles) and clean up old enemy corpses
    update_hazards(dt);
    cleanup_expired_corpses(dt);

    // 5. Campaign extraction holdout & victory / squad wipe check
    update_campaign_extraction(dt);
    check_match_end();
}

net::LobbyStateMsg MatchRoom::build_lobby_state() const {
    net::LobbyStateMsg msg;
    msg.match_id = match_id_;
    msg.mode = mode_;
    msg.map_id = base_map_.id;
    msg.seed = seed_;
    msg.host_player_id = host_player_id_;
    msg.started = started_;
    msg.players = lobby_players_;
    msg.difficulty = difficulty_;
    return msg;
}

net::MatchSummary MatchRoom::build_summary() const {
    net::MatchSummary s;
    s.match_id = match_id_;
    s.mode = mode_;
    s.map_id = base_map_.id;
    s.player_count = static_cast<std::uint8_t>(lobby_players_.size());
    s.max_players = static_cast<std::uint8_t>(kMaxPlayersPerMatch);
    s.in_progress = started_;
    s.difficulty = difficulty_;
    return s;
}

net::WorldSnapshotMsg MatchRoom::build_snapshot_for(std::uint32_t player_id) const {
    net::WorldSnapshotMsg snap;
    snap.match_id = match_id_;
    snap.server_tick = server_tick_;
    snap.elapsed_sec = elapsed_sec_;
    snap.kills = kills_;
    snap.bullets_fired = bullets_fired_;
    snap.director_phase = director_ ? director_->phase() : net::DirectorPhase::BuildUp;
    snap.wave_number = static_cast<std::uint16_t>(director_ ? director_->wave_number() : 1);
    snap.extraction_active = extraction_active_;
    snap.extraction_timer = extraction_timer_;
    snap.extraction_x = extraction_trigger_x_;
    snap.match_over = match_over_;
    snap.victory = victory_;
    snap.paused = paused_;
    snap.paused_by_player_id = paused_by_;
    if (auto it = inputs_.find(player_id); it != inputs_.end()) {
        snap.last_input_seq = it->second.latest.input_seq;
    }

    float max_soldier_x = 0.0f;
    std::uint16_t living_enemies = 0;
    snap.entities.reserve(actors_.size());
    for (const auto& a : actors_) {
        if (a.kind == net::NetEntityKind::Soldier && a.alive) {
            max_soldier_x = std::max(max_soldier_x, a.pos.x);
        } else if (a.kind == net::NetEntityKind::Enemy && a.alive) {
            ++living_enemies;
        }
        net::NetEntityState e;
        e.entity_id = a.entity_id;
        e.owner_player_id = a.owner_player_id;
        e.kind = a.kind;
        e.content_id = a.content_id;
        e.pos = a.pos;
        e.vel_x = a.vel.x;
        e.facing_right = a.facing_right;
        e.anim_state = a.anim;
        e.health = a.health;
        e.max_health = a.max_health;
        e.temp_health = a.temp_health;
        e.mag_ammo = static_cast<std::int16_t>(a.using_sidearm ? a.sidearm_mag : a.primary_mag);
        e.reserve_ammo = static_cast<std::int16_t>(a.using_sidearm ? -1 : a.primary_reserve);
        e.hit_flash = a.hit_flash;
        e.downed = a.downed;
        e.alive = a.alive;
        e.using_sidearm = a.using_sidearm;
        e.pinned = (a.pinned_by_entity_id != 0);
        e.smoke_stunned = (a.smoke_stun_timer > 0.0f);
        e.selected_smoke = a.selected_smoke;
        e.consumable = a.consumable;
        e.downs_count = static_cast<std::uint8_t>(a.downs_count);
        e.frag_grenades = static_cast<std::uint8_t>(a.frag_grenades);
        e.smoke_grenades = static_cast<std::uint8_t>(a.smoke_grenades);
        e.bleedout_timer = a.bleedout_timer;
        e.revive_progress = a.revive_progress;
        e.skill_cooldown = a.skill_cooldown;
        e.shove_cooldown = a.shove_cooldown;
        snap.entities.push_back(e);
    }

    snap.remaining_enemies = living_enemies;
    if (mode_ == net::GameMode::Campaign && extraction_trigger_x_ > 200.0f) {
        snap.campaign_progress = std::clamp((max_soldier_x - 200.0f) / (extraction_trigger_x_ - 200.0f), 0.0f, 1.0f);
    }

    snap.projectiles.reserve(projectiles_.size());
    for (const auto& p : projectiles_) {
        snap.projectiles.push_back({p.proj_id, p.kind, p.pos});
    }

    snap.hazards.reserve(hazards_.size());
    for (const auto& h : hazards_) {
        snap.hazards.push_back({h.zone_id, h.kind, h.x, h.y, h.radius_x, h.radius_y, h.remaining_sec});
    }

    snap.pickups.reserve(pickups_.size());
    for (const auto& pk : pickups_) {
        snap.pickups.push_back({pk.pickup_id, pk.kind, pk.x, pk.y});
    }
    return snap;
}

std::vector<net::CombatEventMsg> MatchRoom::drain_combat_events() {
    std::vector<net::CombatEventMsg> out;
    out.swap(pending_events_);
    return out;
}

std::vector<std::uint32_t> MatchRoom::player_ids() const {
    std::vector<std::uint32_t> ids;
    ids.reserve(lobby_players_.size());
    for (const auto& p : lobby_players_) {
        if (!p.is_bot) {
            ids.push_back(p.player_id);
        }
    }
    return ids;
}

} // namespace undying::server
