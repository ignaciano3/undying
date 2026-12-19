#include "net/MultiplayerScene.hpp"
#include "world/CampaignGenerator.hpp"
#include "world/MapSpatial.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace undying::client {

namespace {

bool is_looping_anim(net::NetAnimState state) noexcept {
    return state == net::NetAnimState::Idle || state == net::NetAnimState::Walk || state == net::NetAnimState::Run ||
           state == net::NetAnimState::Protect;
}

std::string_view cinematic_eat_clip_for(const SpriteAnimationSet* set) noexcept {
    if (set) {
        if (set->find("Eating")) return "Eating";
        if (set->find("Bite")) return "Bite";
    }
    return "Attack";
}

void apply_cinematic_anim(AnimationPlayer& player, const SpriteAnimationSet& set, CinematicAnimKind anim_kind,
                          bool has_dedicated_eat_clip, float fps, float phase_offset, bool force_restart) {
    switch (anim_kind) {
        case CinematicAnimKind::Eat: {
            const std::string_view clip = cinematic_eat_clip_for(&set);
            player.play(clip, has_dedicated_eat_clip, fps, force_restart);
            break;
        }
        case CinematicAnimKind::Walk:
            player.play("Walk", true, fps, force_restart);
            break;
        case CinematicAnimKind::Idle:
        case CinematicAnimKind::EatPauseIdle:
            player.play("Idle", true, fps, force_restart);
            break;
    }
    if (phase_offset > 0.0f) {
        player.update(phase_offset, set);
    }
}

void apply_extraction_soldier_anim(AnimationPlayer& player, ExtractionSoldierAnim anim_kind, float fps,
                                   bool force_restart) {
    switch (anim_kind) {
        case ExtractionSoldierAnim::Idle:
            player.play("Idle", true, fps, force_restart);
            break;
        case ExtractionSoldierAnim::Walk:
            player.play("Walk", true, fps, force_restart);
            break;
        case ExtractionSoldierAnim::Run:
            player.play("Run", true, fps, force_restart);
            break;
        case ExtractionSoldierAnim::Reload:
            player.play("Recharge", false, fps, force_restart);
            break;
    }
}

void apply_extraction_enemy_anim(AnimationPlayer& player, ExtractionEnemyAnim anim_kind, float fps,
                                 bool force_restart) {
    switch (anim_kind) {
        case ExtractionEnemyAnim::Idle:
            player.play("Idle", true, fps, force_restart);
            break;
        case ExtractionEnemyAnim::Walk:
            player.play("Walk", true, fps, force_restart);
            break;
        case ExtractionEnemyAnim::Dead:
            player.play("Dead", false, fps, force_restart);
            break;
    }
}

void apply_zone_clear_soldier_anim(AnimationPlayer& player, ZoneClearSoldierAnim anim_kind, float fps,
                                   bool force_restart) {
    switch (anim_kind) {
        case ZoneClearSoldierAnim::Idle:
            player.play("Idle", true, fps, force_restart);
            break;
        case ZoneClearSoldierAnim::Walk:
            player.play("Walk", true, fps, force_restart);
            break;
        case ZoneClearSoldierAnim::Run:
            player.play("Run", true, fps, force_restart);
            break;
        case ZoneClearSoldierAnim::Reload:
            player.play("Recharge", false, fps, force_restart);
            break;
    }
}

} // namespace

MultiplayerScene::MultiplayerScene(const ContentRegistry& registry, TextureCache& textures, Renderer25D& renderer,
                                   AudioManager& audio, NetworkClient& net, AnimationCache& anims)
    : registry_(registry), textures_(textures), renderer_(renderer), audio_(audio), net_(net), anims_(anims) {}

void MultiplayerScene::enter_match(const net::LobbyStateMsg& lobby) {
    match_id_ = lobby.match_id;
    active_mode_ = lobby.mode;
    const MapDef* base_map = registry_.find_map(lobby.map_id);
    if (!base_map && !registry_.maps().empty()) {
        base_map = &registry_.maps().front();
    }

    entities_.clear();
    projectiles_.clear();
    hazards_.clear();
    pickups_.clear();
    vfx_.clear();
    obstacles_.clear();
    defeat_cinematic_.reset();
    extraction_cinematic_.reset();
    zone_clear_cinematic_.reset();
    next_smoke_id_ = 0xF0000000u;
    match_over_settled_ = false;
    camera_initialized_ = false;
    last_snapshot_counter_ = 0;
    pending_edge_flags_ = 0;
    charging_throw_ = false;
    throw_charge_sec_ = 0.0f;
    hud_state_.reset_for_match();
    has_active_map_ = false;

    if (base_map) {
        if (lobby.mode == net::GameMode::Campaign) {
            active_map_ =
                CampaignGenerator::generate(registry_, *base_map, lobby.seed, kDefaultCampaignMiddleChunks).stitched_map;
        } else if (lobby.mode == net::GameMode::Survival) {
            active_map_ = repeat_map_horizontally(*base_map, registry_.gameplay_config().survival_map_repeats);
        } else {
            active_map_ = *base_map;
        }
        has_active_map_ = true;

        renderer_.set_map(active_map_, registry_.gameplay_config());
        camera_.map_width = active_map_.width;
        camera_.road_y_min = active_map_.road_y_min;
        camera_.road_y_max = active_map_.road_y_max;
        camera_.circular_wrap = active_map_.circular_wrap;
        camera_.x = 0.0f;
        camera_.y = 0.0f;
        camera_.trauma = 0.0f;
        camera_.shake_offset_x = 0.0f;
        camera_.shake_offset_y = 0.0f;

        obstacles_ = load_map_obstacles(active_map_, textures_);
        audio_.play_playlist(active_map_.music_calm_playlist_id);
    }
}

void MultiplayerScene::handle_event(const SDL_Event& event) {
    const auto& snap = net_.latest_snapshot();
    const bool is_paused = snap && snap->paused && !snap->match_over;

    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        if ((event.key.key == SDLK_ESCAPE || event.key.key == SDLK_P) &&
            snap && !snap->match_over && !ImGui::GetIO().WantTextInput) {
            net_.set_paused(!snap->paused);
            return;
        }
        if (event.key.key == SDLK_F1) {
            hud_state_.show_inspector = !hud_state_.show_inspector;
        } else if (event.key.key == SDLK_F2) {
            renderer_.set_debug_overlay(!renderer_.debug_overlay());
        } else if (!is_paused) {
            if (event.key.key == SDLK_R) {
                pending_edge_flags_ |= net::InputFlags::kReload;
            } else if (event.key.key == SDLK_K || event.key.key == SDLK_F) {
                pending_edge_flags_ |= net::InputFlags::kShove;
            } else if (event.key.key == SDLK_Q) {
                pending_edge_flags_ |= net::InputFlags::kSwitchWeapon;
            } else if (event.key.key == SDLK_TAB || event.key.key == SDLK_C) {
                pending_edge_flags_ |= net::InputFlags::kCycleGrenade;
            } else if (event.key.key == SDLK_H) {
                pending_edge_flags_ |= net::InputFlags::kHealSelf;
            } else if (event.key.key == SDLK_G) {
                charging_throw_ = true;
                throw_charge_sec_ = 0.0f;
            }
        }
    } else if (event.type == SDL_EVENT_KEY_UP) {
        if (event.key.key == SDLK_G && charging_throw_) {
            if (!is_paused) {
                pending_throw_charge_ = std::clamp(throw_charge_sec_ / kMaxThrowChargeSec, 0.0f, 1.0f);
                pending_edge_flags_ |= net::InputFlags::kThrowRelease;
            }
            charging_throw_ = false;
            throw_charge_sec_ = 0.0f;
        }
    }
}

void MultiplayerScene::ingest_snapshot(const net::WorldSnapshotMsg& snap) {
    if (defeat_cinematic_.active() || extraction_cinematic_.active() || zone_clear_cinematic_.active() ||
        match_over_settled_) {
        return;
    }

    std::unordered_set<std::uint32_t> seen_entities;
    seen_entities.reserve(snap.entities.size());

    for (const auto& es : snap.entities) {
        seen_entities.insert(es.entity_id);
        auto it = entities_.find(es.entity_id);
        if (it != entities_.end() && (it->second.state.kind != es.kind || it->second.state.content_id != es.content_id)) {
            it = entities_.erase(it);
        }
        if (it == entities_.end()) {
            VisualEntity ve;
            ve.state = es;
            ve.visual_pos = es.pos;
            ve.last_anim = es.anim_state;

            if (es.kind == net::NetEntityKind::Soldier) {
                if (const auto* sdef = registry_.find_soldier_by_id(es.content_id)) {
                    ve.sprite_dir = sdef->sprite_dir;
                    ve.half_w = sdef->footprint_half_w;
                    ve.half_d = sdef->footprint_half_d;
                    ve.height = sdef->height;
                    ve.base_scale = 2.05f;
                }
            } else {
                if (const auto* edef = registry_.find_enemy_by_id(es.content_id)) {
                    ve.sprite_dir = edef->sprite_dir;
                    ve.half_w = edef->footprint_half_w;
                    ve.half_d = edef->footprint_half_d;
                    ve.height = edef->height;
                    const auto* set = anims_.get(ve.sprite_dir);
                    const auto* idle = set ? set->find_or_fallback("Idle") : nullptr;
                    ve.base_scale = (idle && idle->frame_size <= 96) ? 2.15f : 2.0f;
                }
            }
            ve.anim.play(net::net_anim_clip(es.anim_state), is_looping_anim(es.anim_state), 0.0f, true);
            entities_.emplace(es.entity_id, std::move(ve));
        } else {
            auto& ve = it->second;
            if (es.anim_state != ve.last_anim) {
                ve.anim.play(net::net_anim_clip(es.anim_state), is_looping_anim(es.anim_state), 0.0f, true);
                ve.last_anim = es.anim_state;
            }
            // Snap if teleported far (e.g. wrap-around)
            if (std::abs(es.pos.x - ve.visual_pos.x) > 400.0f) {
                ve.visual_pos = es.pos;
            }
            ve.state = es;
        }
    }

    for (auto it = entities_.begin(); it != entities_.end();) {
        if (!seen_entities.contains(it->first)) {
            it = entities_.erase(it);
        } else {
            ++it;
        }
    }

    std::unordered_set<std::uint32_t> seen_proj;
    for (const auto& ps : snap.projectiles) {
        seen_proj.insert(ps.proj_id);
        auto it = projectiles_.find(ps.proj_id);
        if (it == projectiles_.end()) {
            projectiles_.emplace(ps.proj_id, VisualProjectile{ps, ps.pos});
        } else {
            it->second.state = ps;
        }
    }
    for (auto it = projectiles_.begin(); it != projectiles_.end();) {
        if (!seen_proj.contains(it->first)) {
            it = projectiles_.erase(it);
        } else {
            ++it;
        }
    }

    hazards_ = snap.hazards;
    pickups_ = snap.pickups;

    if (snap.match_over) {
        if (!snap.victory) {
            start_defeat_cinematic(snap);
        } else if (active_mode_ == net::GameMode::Campaign) {
            start_extraction_cinematic(snap);
        } else if (active_mode_ == net::GameMode::ClearTheZone) {
            start_zone_clear_cinematic(snap);
        } else {
            settle_victory_scene();
        }
    }
}

void MultiplayerScene::start_defeat_cinematic(const net::WorldSnapshotMsg& snap) {
    std::vector<DefeatCorpseInput> corpses;
    std::vector<DefeatEnemyInput> living_enemies;

    for (auto& [id, ve] : entities_) {
        if (ve.state.kind == net::NetEntityKind::Soldier) {
            ve.state.alive = false;
            ve.state.downed = false;
            ve.state.hit_flash = 0.0f;
            ve.visual_pos.z = 0.0f;
            ve.state.pos = ve.visual_pos;
            if (ve.anim.current_clip() != "Dead") {
                ve.anim.play("Dead", false, 9.0f, true);
                ve.last_anim = net::NetAnimState::Dead;
            }
            corpses.push_back({id, ve.state.owner_player_id, ve.visual_pos,
                               ve.state.owner_player_id == net_.player_id(),
                               !net::is_bot_player_id(ve.state.owner_player_id)});
        } else if (ve.state.kind == net::NetEntityKind::Enemy && ve.state.alive) {
            ve.state.smoke_stunned = false;
            ve.state.hit_flash = 0.0f;
            const auto* edef = registry_.find_enemy_by_id(ve.state.content_id);
            const auto* set = anims_.get(ve.sprite_dir);
            const bool has_dedicated_eat =
                set && (set->find("Eating") != nullptr || set->find("Bite") != nullptr);
            const bool prefers_still = edef && edef->behavior_profile == "scream_summoner";
            const float walk_speed = edef ? edef->walk_speed : 85.0f;
            living_enemies.push_back({id, ve.visual_pos, 0.0f, ve.half_w, ve.half_d, ve.height, walk_speed,
                                      ve.state.facing_right, has_dedicated_eat, prefers_still});
        }
    }

    projectiles_.clear();
    defeat_cinematic_.begin(active_map_, match_id_ ^ snap.server_tick, corpses, living_enemies);

    for (auto& [id, ve] : entities_) {
        if (ve.state.kind != net::NetEntityKind::Enemy || !ve.state.alive) {
            continue;
        }
        const DefeatEnemyState* ce = defeat_cinematic_.find_enemy(id);
        if (!ce) continue;
        ve.visual_pos = ce->pos;
        ve.state.pos = ce->pos;
        ve.state.facing_right = ce->facing_right;
        ve.last_cinematic_anim = ce->anim;
        if (const auto* set = anims_.get(ve.sprite_dir)) {
            apply_cinematic_anim(ve.anim, *set, ce->anim, ce->has_dedicated_eat_clip, ce->anim_fps, ce->anim_phase,
                                 true);
        }
    }
}

void MultiplayerScene::start_extraction_cinematic(const net::WorldSnapshotMsg& snap) {
    std::vector<ExtractionSoldierInput> living_soldiers;
    std::vector<ExtractionEnemyInput> living_enemies;

    for (auto& [id, ve] : entities_) {
        if (ve.state.kind == net::NetEntityKind::Soldier) {
            if (!ve.state.alive) {
                continue;
            }
            const bool was_downed = ve.state.downed || ve.state.pinned;
            ve.state.alive = true;
            ve.state.downed = false;
            ve.state.pinned = false;
            ve.state.hit_flash = 0.0f;
            ve.visual_pos.z = 0.0f;
            ve.state.pos = ve.visual_pos;
            ve.cinematic_hidden = false;

            const auto* sdef = registry_.find_soldier_by_id(ve.state.content_id);
            const float walk_spd = sdef ? sdef->walk_speed : 190.0f;
            const float sprint_spd = sdef ? sdef->sprint_speed : 310.0f;
            living_soldiers.push_back({id, ve.visual_pos, ve.half_w, ve.half_d, ve.height, walk_spd, sprint_spd,
                                       ve.state.facing_right, was_downed,
                                       ve.state.owner_player_id == net_.player_id()});
        } else if (ve.state.kind == net::NetEntityKind::Enemy && ve.state.alive) {
            ve.state.smoke_stunned = false;
            ve.state.hit_flash = 0.0f;
            const auto* edef = registry_.find_enemy_by_id(ve.state.content_id);
            const float walk_spd = edef ? edef->walk_speed : 85.0f;
            living_enemies.push_back({id, ve.visual_pos, 0.0f, ve.half_w, ve.half_d, ve.height, walk_spd,
                                      ve.state.facing_right});
        }
    }

    projectiles_.clear();
    extraction_cinematic_.begin(active_map_, match_id_ ^ snap.server_tick, snap.extraction_x, living_soldiers,
                                living_enemies);

    for (auto& [id, ve] : entities_) {
        if (ve.state.kind == net::NetEntityKind::Soldier && ve.state.alive) {
            const ExtractionSoldierState* cs = extraction_cinematic_.find_soldier(id);
            if (!cs) continue;
            ve.visual_pos = cs->pos;
            ve.state.pos = cs->pos;
            ve.state.facing_right = cs->facing_right;
            ve.last_extract_soldier_anim = cs->anim;
            ve.cinematic_hidden = (cs->phase == ExtractionSoldierPhase::Extracted);
            apply_extraction_soldier_anim(ve.anim, cs->anim, cs->anim_fps, true);
        } else if (ve.state.kind == net::NetEntityKind::Enemy && ve.state.alive) {
            const ExtractionEnemyState* ce = extraction_cinematic_.find_enemy(id);
            if (!ce) continue;
            ve.visual_pos = ce->pos;
            ve.state.pos = ce->pos;
            ve.state.facing_right = ce->facing_right;
            ve.state.alive = ce->alive;
            ve.last_extract_enemy_anim = ce->anim;
            apply_extraction_enemy_anim(ve.anim, ce->anim, ce->anim_fps, true);
        }
    }

    apply_extraction_events();
}

void MultiplayerScene::apply_extraction_events() {
    for (const auto& ev : extraction_cinematic_.drain_events()) {
        switch (ev.kind) {
            case ExtractionEventKind::BeaconFlare:
                vfx_.add_glow({ev.pos, ev.radius, SDL_Color{95, 255, 165, 240}, 0.75f, 0.75f});
                audio_.play_sfx("extraction", 0.95f);
                break;
            case ExtractionEventKind::SmokePop:
                hazards_.push_back({next_smoke_id_++, net::NetHazardKind::SmokeCloud, ev.pos.x, ev.pos.y, ev.radius,
                                    ev.radius * 0.42f, 12.0f});
                vfx_.add_glow({ev.pos, ev.radius * 0.9f, SDL_Color{190, 215, 235, 185}, 0.38f, 0.38f});
                audio_.play_sfx("smoke_pop", 0.85f);
                break;
            case ExtractionEventKind::SoldierRevived:
                vfx_.add_glow({ev.pos, ev.radius, SDL_Color{90, 255, 160, 225}, 0.35f, 0.35f});
                audio_.play_sfx("revive_heal", 0.85f);
                break;
            case ExtractionEventKind::BombImpact:
                vfx_.add_glow({ev.pos, ev.radius, SDL_Color{255, 175, 65, 255}, 0.34f, 0.34f});
                camera_.add_trauma(0.28f, 0.55f);
                audio_.play_sfx("explosion", 0.90f);
                break;
        }
    }
}

void MultiplayerScene::start_zone_clear_cinematic(const net::WorldSnapshotMsg& snap) {
    std::vector<ZoneClearSoldierInput> living_soldiers;

    for (auto& [id, ve] : entities_) {
        if (ve.state.kind != net::NetEntityKind::Soldier || !ve.state.alive) {
            continue;
        }
        const bool was_downed = ve.state.downed || ve.state.pinned;
        ve.state.alive = true;
        ve.state.downed = false;
        ve.state.pinned = false;
        ve.state.hit_flash = 0.0f;
        ve.visual_pos.z = 0.0f;
        ve.state.pos = ve.visual_pos;
        ve.cinematic_hidden = false;

        const auto* sdef = registry_.find_soldier_by_id(ve.state.content_id);
        const float walk_spd = sdef ? sdef->walk_speed : 190.0f;
        const float sprint_spd = sdef ? sdef->sprint_speed : 310.0f;
        living_soldiers.push_back({id, ve.visual_pos, ve.half_w, ve.half_d, ve.height, walk_spd, sprint_spd,
                                   ve.state.facing_right, was_downed,
                                   ve.state.owner_player_id == net_.player_id()});
    }

    projectiles_.clear();
    zone_clear_cinematic_.begin(active_map_, match_id_ ^ snap.server_tick, living_soldiers);

    for (auto& [id, ve] : entities_) {
        if (ve.state.kind != net::NetEntityKind::Soldier || !ve.state.alive) {
            continue;
        }
        const ZoneClearSoldierState* cs = zone_clear_cinematic_.find_soldier(id);
        if (!cs) continue;
        ve.visual_pos = cs->pos;
        ve.state.pos = cs->pos;
        ve.state.facing_right = cs->facing_right;
        ve.last_zone_clear_anim = cs->anim;
        apply_zone_clear_soldier_anim(ve.anim, cs->anim, cs->anim_fps, true);
    }

    apply_zone_clear_events();
}

void MultiplayerScene::apply_zone_clear_events() {
    for (const auto& ev : zone_clear_cinematic_.drain_events()) {
        switch (ev.kind) {
            case ZoneClearEventKind::ZoneClearedFlare:
                vfx_.add_glow({ev.pos, ev.radius, SDL_Color{255, 225, 125, 215}, 0.75f, 0.75f});
                audio_.play_sfx("revive_heal", 0.80f);
                break;
            case ZoneClearEventKind::SoldierRevived:
                vfx_.add_glow({ev.pos, ev.radius, SDL_Color{90, 255, 160, 225}, 0.35f, 0.35f});
                audio_.play_sfx("revive_heal", 0.85f);
                break;
            case ZoneClearEventKind::ReloadClick:
                audio_.play_sfx("reload", 0.72f);
                break;
        }
    }
}

void MultiplayerScene::settle_victory_scene() {
    match_over_settled_ = true;
    projectiles_.clear();
    for (auto& [_, ve] : entities_) {
        if (!ve.state.alive) continue;
        ve.state.hit_flash = 0.0f;
        ve.visual_pos.z = 0.0f;
        ve.state.pos = ve.visual_pos;
        if (ve.anim.current_clip() != "Idle") {
            ve.anim.play("Idle", true, 7.0f, true);
            ve.last_anim = net::NetAnimState::Idle;
        }
    }
}

void MultiplayerScene::ingest_combat_events() {
    float gunfire_trauma = 0.0f;
    float gunfire_cap = 0.0f;
    float heavy_trauma = 0.0f;
    float heavy_cap = 0.0f;
    auto push_gunfire_trauma = [&](float amount, float cap) {
        gunfire_trauma = std::max(gunfire_trauma, amount);
        gunfire_cap = std::max(gunfire_cap, cap);
    };
    auto push_heavy_trauma = [&](float amount, float cap) {
        heavy_trauma = std::max(heavy_trauma, amount);
        heavy_cap = std::max(heavy_cap, cap);
    };

    for (const auto& ev : net_.drain_combat_events()) {
        switch (ev.kind) {
            case net::CombatEventKind::Shot: {
                const bool piercing = (ev.flags & 1U) != 0;
                const bool rapid_smg = (ev.flags & 2U) != 0;
                const bool sidearm = (ev.flags & 4U) != 0;
                vfx_.add_glow({ev.pos, 54.0f, SDL_Color{255, 215, 110, 235}, 0.07f, 0.07f});
                vfx_.add_tracer({ev.pos, Vec3{ev.target_x, ev.pos.y, ev.pos.z},
                                 piercing ? SDL_Color{150, 235, 255, 235} : SDL_Color{255, 230, 145, 220}, 0.07f});
                push_gunfire_trauma(piercing ? 0.16f : 0.07f, piercing ? 0.32f : 0.24f);
                if (piercing) audio_.play_sfx("shot_sniper", 0.92f);
                else if (sidearm) audio_.play_sfx("shot_pistol", 0.72f);
                else if (rapid_smg) audio_.play_sfx("shot_smg", 0.62f);
                else audio_.play_sfx("shot_rifle", 0.78f);
                break;
            }
            case net::CombatEventKind::Hit: {
                const bool headshot = (ev.flags & 1U) != 0;
                const SDL_Color col = headshot ? SDL_Color{255, 235, 65, 255} : SDL_Color{255, 110, 80, 210};
                vfx_.add_glow({ev.pos, ev.radius > 1.0f ? ev.radius : (headshot ? 54.0f : 36.0f), col,
                               headshot ? 0.16f : 0.09f, headshot ? 0.16f : 0.09f});
                if (headshot) {
                    push_gunfire_trauma(0.06f, 0.28f);
                    audio_.play_sfx("headshot", 0.88f);
                } else {
                    audio_.play_sfx("hit", 0.52f);
                }
                break;
            }
            case net::CombatEventKind::Shove:
                push_gunfire_trauma(0.10f, 0.26f);
                audio_.play_sfx("shove", 0.85f);
                for (auto& [_, ve] : entities_) {
                    if (ve.state.kind == net::NetEntityKind::Soldier &&
                        std::abs(ve.visual_pos.x - ev.pos.x) < 40.0f &&
                        std::abs(ve.visual_pos.y - ev.pos.y) < 30.0f) {
                        ve.anim.play("Attack", false, 16.0f, true);
                    }
                }
                break;
            case net::CombatEventKind::Explosion: {
                const bool is_acid = (ev.flags == 2);
                const SDL_Color col = is_acid ? SDL_Color{85, 245, 95, 240} : SDL_Color{255, 165, 55, 255};
                vfx_.add_glow({ev.pos, ev.radius * 0.95f, col, 0.28f, 0.28f});
                if (is_acid) {
                    push_heavy_trauma(0.14f, 0.35f);
                } else if ((ev.flags & 1U) != 0) {
                    push_heavy_trauma(0.45f, 0.78f);
                } else {
                    push_heavy_trauma(0.38f, 0.72f);
                }
                audio_.play_sfx(is_acid ? "venom_spit" : "explosion", is_acid ? 0.80f : 0.95f);
                break;
            }
            case net::CombatEventKind::SmokePop:
                vfx_.add_glow({ev.pos, ev.radius * 0.9f, SDL_Color{190, 210, 230, 180}, 0.35f, 0.35f});
                audio_.play_sfx("smoke_pop", 0.85f);
                break;
            case net::CombatEventKind::WitchScream:
                vfx_.add_glow({ev.pos, ev.radius, SDL_Color{255, 45, 70, 230}, 0.55f, 0.55f});
                push_heavy_trauma(0.42f, 0.72f);
                audio_.play_sfx("witch_scream", 1.0f);
                break;
            case net::CombatEventKind::VenomSpray:
                vfx_.add_tracer({ev.pos, Vec3{ev.target_x, ev.pos.y, ev.pos.z}, SDL_Color{80, 250, 100, 235}, 0.18f});
                vfx_.add_glow({ev.pos, 48.0f, SDL_Color{80, 250, 100, 210}, 0.18f, 0.18f});
                audio_.play_sfx("venom_spit", 0.82f);
                break;
            case net::CombatEventKind::GuardBlock:
                vfx_.add_glow({ev.pos, 38.0f, SDL_Color{140, 210, 255, 235}, 0.12f, 0.12f});
                audio_.play_sfx("guard_block", 0.85f);
                break;
            case net::CombatEventKind::Downed:
            case net::CombatEventKind::PinStart:
                vfx_.add_glow({ev.pos, 64.0f, SDL_Color{255, 50, 50, 220}, 0.30f, 0.30f});
                push_heavy_trauma(0.28f, 0.55f);
                audio_.play_sfx("downed", 0.90f);
                break;
            case net::CombatEventKind::Revived:
            case net::CombatEventKind::PinBreak:
            case net::CombatEventKind::HealUsed:
                vfx_.add_glow({ev.pos, 64.0f, SDL_Color{90, 255, 160, 220}, 0.28f, 0.28f});
                audio_.play_sfx("revive_heal", 0.85f);
                break;
            case net::CombatEventKind::PickupCollected:
                vfx_.add_glow({ev.pos, 48.0f, SDL_Color{255, 225, 110, 220}, 0.20f, 0.20f});
                audio_.play_sfx("pickup", 0.80f);
                break;
            case net::CombatEventKind::ExtractionStarted:
                vfx_.add_glow({ev.pos, 220.0f, SDL_Color{90, 255, 160, 235}, 0.65f, 0.65f});
                push_heavy_trauma(0.40f, 0.70f);
                audio_.play_sfx("extraction", 0.95f);
                break;
            default:
                break;
        }
    }

    if (gunfire_trauma > 0.0f) {
        camera_.add_trauma(gunfire_trauma, gunfire_cap);
    }
    if (heavy_trauma > 0.0f) {
        camera_.add_trauma(heavy_trauma, heavy_cap);
    }
}

void MultiplayerScene::update(float dt) {
    const float clamped_dt = std::clamp(dt, 0.0f, 0.05f);
    renderer_.update_ambient(clamped_dt);

    if (net_.snapshot_counter() != last_snapshot_counter_ && net_.latest_snapshot()) {
        last_snapshot_counter_ = net_.snapshot_counter();
        ingest_snapshot(*net_.latest_snapshot());
    }
    ingest_combat_events();

    const bool is_match_over = net_.latest_snapshot() && net_.latest_snapshot()->match_over;
    const bool is_paused =
        net_.latest_snapshot() && net_.latest_snapshot()->paused && !is_match_over;

    if (is_paused || is_match_over) {
        pending_edge_flags_ = 0;
        pending_throw_charge_ = 0.0f;
        charging_throw_ = false;
        throw_charge_sec_ = 0.0f;
    } else {
        if (charging_throw_) {
            throw_charge_sec_ = std::min(kMaxThrowChargeSec, throw_charge_sec_ + clamped_dt);
        }

        // Send sequenced player inputs at ~60 Hz
        input_send_accum_ += clamped_dt;
        if (input_send_accum_ >= (1.0f / 60.0f) || pending_edge_flags_ != 0) {
            input_send_accum_ = 0.0f;
            const bool ui_wants_kb = ImGui::GetIO().WantCaptureKeyboard;
            const bool* keys = SDL_GetKeyboardState(nullptr);

            net::ClientInputMsg inp{};
            inp.input_seq = ++input_seq_;
            inp.flags = pending_edge_flags_;
            inp.throw_charge = pending_throw_charge_;
            pending_edge_flags_ = 0;
            pending_throw_charge_ = 0.0f;

            if (!ui_wants_kb) {
                if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT]) inp.move_x -= 1.0f;
                if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) inp.move_x += 1.0f;
                if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) inp.move_y -= 1.0f;
                if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN]) inp.move_y += 1.0f;
                if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT] ||
                    ((SDL_GetModState() & SDL_KMOD_SHIFT) != 0)) {
                    inp.flags |= net::InputFlags::kSprint;
                }
                if (keys[SDL_SCANCODE_J] || keys[SDL_SCANCODE_SPACE]) {
                    inp.flags |= net::InputFlags::kShoot;
                }
                if (keys[SDL_SCANCODE_K] || keys[SDL_SCANCODE_F]) {
                    inp.flags |= net::InputFlags::kShove;
                }
                if (keys[SDL_SCANCODE_E]) {
                    inp.flags |= net::InputFlags::kInteract;
                }
            }
            net_.send_input(inp);
        }
    }

    const std::string_view calm_playlist =
        (has_active_map_ && !active_map_.music_calm_playlist_id.empty())
            ? std::string_view(active_map_.music_calm_playlist_id)
            : std::string_view("default");

    if (defeat_cinematic_.active()) {
        defeat_cinematic_.update(clamped_dt);

        for (auto it = hazards_.begin(); it != hazards_.end();) {
            it->remaining_sec -= clamped_dt;
            it = (it->remaining_sec <= 0.0f) ? hazards_.erase(it) : std::next(it);
        }

        for (auto& [id, ve] : entities_) {
            const auto* set = anims_.get(ve.sprite_dir);
            if (ve.state.kind == net::NetEntityKind::Enemy && ve.state.alive) {
                if (const DefeatEnemyState* ce = defeat_cinematic_.find_enemy(id)) {
                    ve.visual_pos = ce->pos;
                    ve.state.pos = ce->pos;
                    ve.state.facing_right = ce->facing_right;
                    if (ce->anim != ve.last_cinematic_anim) {
                        if (set) {
                            apply_cinematic_anim(ve.anim, *set, ce->anim, ce->has_dedicated_eat_clip, ce->anim_fps,
                                                 0.0f, true);
                        }
                        ve.last_cinematic_anim = ce->anim;
                    }
                }
            }
            if (set) {
                ve.anim.update(clamped_dt, *set);
            }
        }

        if (defeat_cinematic_.has_focal_point()) {
            const Vec3 cam_target = defeat_cinematic_.camera_target();
            if (!camera_initialized_ && has_active_map_) {
                camera_.x = std::clamp(cam_target.x - kVirtualWidth * 0.5f, 0.0f,
                                       std::max(0.0f, active_map_.width - kVirtualWidth));
                camera_.y = camera_.desired_y_for(cam_target.y);
                camera_initialized_ = true;
            } else {
                camera_.follow(cam_target.x, cam_target.y, clamped_dt * 0.45f);
            }
        }
        if (!hud_state_.manual_mood_override) {
            const float cur_pale = renderer_.mood_pale_blend();
            renderer_.set_mood_pale_blend(cur_pale + (0.78f - cur_pale) * std::min(1.0f, clamped_dt * 0.65f));
        }
        if (audio_.active_playlist() != calm_playlist) {
            audio_.play_playlist(calm_playlist);
        }
        camera_.update_shake(clamped_dt);
        vfx_.update(clamped_dt);
        return;
    }

    if (extraction_cinematic_.active()) {
        extraction_cinematic_.update(clamped_dt);
        apply_extraction_events();

        for (auto it = hazards_.begin(); it != hazards_.end();) {
            it->remaining_sec -= clamped_dt;
            it = (it->remaining_sec <= 0.0f) ? hazards_.erase(it) : std::next(it);
        }

        for (auto& [id, ve] : entities_) {
            const auto* set = anims_.get(ve.sprite_dir);
            if (ve.state.kind == net::NetEntityKind::Soldier && ve.state.alive) {
                if (const ExtractionSoldierState* cs = extraction_cinematic_.find_soldier(id)) {
                    ve.visual_pos = cs->pos;
                    ve.state.pos = cs->pos;
                    ve.state.facing_right = cs->facing_right;
                    ve.cinematic_hidden = (cs->phase == ExtractionSoldierPhase::Extracted);
                    if (cs->anim != ve.last_extract_soldier_anim) {
                        apply_extraction_soldier_anim(ve.anim, cs->anim, cs->anim_fps, true);
                        ve.last_extract_soldier_anim = cs->anim;
                    }
                }
            } else if (ve.state.kind == net::NetEntityKind::Enemy) {
                if (const ExtractionEnemyState* ce = extraction_cinematic_.find_enemy(id)) {
                    ve.visual_pos = ce->pos;
                    ve.state.pos = ce->pos;
                    ve.state.facing_right = ce->facing_right;
                    ve.state.alive = ce->alive;
                    if (ce->anim != ve.last_extract_enemy_anim) {
                        apply_extraction_enemy_anim(ve.anim, ce->anim, ce->anim_fps, true);
                        ve.last_extract_enemy_anim = ce->anim;
                    }
                }
            }
            if (set) {
                ve.anim.update(clamped_dt, *set);
            }
        }

        const Vec3 cam_target = extraction_cinematic_.camera_target();
        if (!camera_initialized_ && has_active_map_) {
            camera_.x = std::clamp(cam_target.x - kVirtualWidth * 0.5f, 0.0f,
                                   std::max(0.0f, active_map_.width - kVirtualWidth));
            camera_.y = camera_.desired_y_for(cam_target.y);
            camera_initialized_ = true;
        } else {
            camera_.follow(cam_target.x, cam_target.y, clamped_dt * 0.55f);
        }
        if (!hud_state_.manual_mood_override) {
            const float cur_pale = renderer_.mood_pale_blend();
            renderer_.set_mood_pale_blend(cur_pale + (0.0f - cur_pale) * std::min(1.0f, clamped_dt * 0.75f));
        }
        if (audio_.active_playlist() != calm_playlist) {
            audio_.play_playlist(calm_playlist);
        }
        camera_.update_shake(clamped_dt);
        vfx_.update(clamped_dt);
        return;
    }

    if (zone_clear_cinematic_.active()) {
        zone_clear_cinematic_.update(clamped_dt);
        apply_zone_clear_events();

        for (auto it = hazards_.begin(); it != hazards_.end();) {
            it->remaining_sec -= clamped_dt;
            it = (it->remaining_sec <= 0.0f) ? hazards_.erase(it) : std::next(it);
        }

        for (auto& [id, ve] : entities_) {
            const auto* set = anims_.get(ve.sprite_dir);
            if (ve.state.kind == net::NetEntityKind::Soldier && ve.state.alive) {
                if (const ZoneClearSoldierState* cs = zone_clear_cinematic_.find_soldier(id)) {
                    ve.visual_pos = cs->pos;
                    ve.state.pos = cs->pos;
                    ve.state.facing_right = cs->facing_right;
                    if (cs->anim != ve.last_zone_clear_anim) {
                        apply_zone_clear_soldier_anim(ve.anim, cs->anim, cs->anim_fps, true);
                        ve.last_zone_clear_anim = cs->anim;
                    }
                }
            }
            if (set) {
                ve.anim.update(clamped_dt, *set);
            }
        }

        const Vec3 cam_target = zone_clear_cinematic_.camera_target();
        if (!camera_initialized_ && has_active_map_) {
            camera_.x = std::clamp(cam_target.x - kVirtualWidth * 0.5f, 0.0f,
                                   std::max(0.0f, active_map_.width - kVirtualWidth));
            camera_.y = camera_.desired_y_for(cam_target.y);
            camera_initialized_ = true;
        } else {
            camera_.follow(cam_target.x, cam_target.y, clamped_dt * 0.55f);
        }
        if (!hud_state_.manual_mood_override) {
            const float cur_pale = renderer_.mood_pale_blend();
            renderer_.set_mood_pale_blend(cur_pale + (0.0f - cur_pale) * std::min(1.0f, clamped_dt * 0.85f));
        }
        if (audio_.active_playlist() != calm_playlist) {
            audio_.play_playlist(calm_playlist);
        }
        camera_.update_shake(clamped_dt);
        vfx_.update(clamped_dt);
        return;
    }

    // Subtle automatic Bright <-> Pale atmosphere shift & dynamic combat music playlist driven by AI Director
    if (const auto& snap = net_.latest_snapshot()) {
        if (!hud_state_.manual_mood_override) {
            const float target_pale = (snap->director_phase == net::DirectorPhase::Peak || snap->extraction_active)
                                          ? 0.62f
                                          : 0.08f;
            const float cur_pale = renderer_.mood_pale_blend();
            renderer_.set_mood_pale_blend(cur_pale + (target_pale - cur_pale) * std::min(1.0f, clamped_dt * 1.2f));
        }
        const std::string_view horde_playlist =
            (has_active_map_ && !active_map_.music_horde_playlist_id.empty())
                ? std::string_view(active_map_.music_horde_playlist_id)
                : std::string_view("combat_horde");
        const std::string_view desired_playlist =
            snap->extraction_active
                ? std::string_view("extraction_finale")
                : (snap->director_phase == net::DirectorPhase::Peak ? horde_playlist : calm_playlist);
        if (audio_.active_playlist() != desired_playlist) {
            audio_.play_playlist(desired_playlist);
        }
    }

    // Smooth entity & projectile interpolation + animation playback
    const float lerp_t = 1.0f - std::exp(-18.0f * clamped_dt);
    float squad_sum_x = 0.0f;
    float squad_sum_y = 0.0f;
    float local_player_y = 0.0f;
    bool has_local_player_y = false;
    int squad_count = 0;

    for (auto& [_, ve] : entities_) {
        ve.visual_pos.x += (ve.state.pos.x - ve.visual_pos.x) * lerp_t;
        ve.visual_pos.y += (ve.state.pos.y - ve.visual_pos.y) * lerp_t;
        ve.visual_pos.z += (ve.state.pos.z - ve.visual_pos.z) * lerp_t;

        if (const auto* set = anims_.get(ve.sprite_dir)) {
            ve.anim.update(clamped_dt, *set);
        }

        if (ve.state.kind == net::NetEntityKind::Soldier && ve.state.alive) {
            squad_sum_x += ve.visual_pos.x;
            squad_sum_y += ve.visual_pos.y;
            if (ve.state.owner_player_id == net_.player_id()) {
                local_player_y = ve.visual_pos.y;
                has_local_player_y = true;
            }
            ++squad_count;
        }
    }

    for (auto& [_, vp] : projectiles_) {
        const float dx = vp.state.pos.x - vp.visual_pos.x;
        if (std::abs(dx) > 0.5f) {
            vp.facing_right = dx >= 0.0f;
        }
        vp.visual_pos.x += dx * lerp_t;
        vp.visual_pos.y += (vp.state.pos.y - vp.visual_pos.y) * lerp_t;
        vp.visual_pos.z += (vp.state.pos.z - vp.visual_pos.z) * lerp_t;
        vp.age_sec += dt;
    }

    if (squad_count > 0) {
        const float centroid_x = squad_sum_x / static_cast<float>(squad_count);
        const float target_y = has_local_player_y ? local_player_y : (squad_sum_y / static_cast<float>(squad_count));
        if (!camera_initialized_ && has_active_map_) {
            camera_.x = std::clamp(centroid_x - kVirtualWidth * 0.5f, 0.0f,
                                   std::max(0.0f, active_map_.width - kVirtualWidth));
            camera_.y = camera_.desired_y_for(target_y);
            camera_initialized_ = true;
        } else {
            camera_.follow(centroid_x, target_y, clamped_dt);
        }
    }
    camera_.update_shake(clamped_dt);

    vfx_.update(clamped_dt);
}

void MultiplayerScene::render() {
    renderer_.begin_frame(camera_);

    submit_map_obstacles(renderer_, obstacles_);

    for (const auto& hz : hazards_) {
        const float fade = std::clamp(hz.remaining_sec / 1.5f, 0.0f, 1.0f);
        renderer_.submit_hazard({Vec3{hz.x, hz.y, 0.0f}, hz.radius_x, hz.radius_y,
                                 hz.kind == net::NetHazardKind::SmokeCloud, fade});
    }

    if (active_mode_ == net::GameMode::Campaign && net_.latest_snapshot() &&
        net_.latest_snapshot()->extraction_x > 100.0f) {
        const float mid_y = (active_map_.road_y_min + active_map_.road_y_max) * 0.5f;
        renderer_.submit_beacon(
            {net_.latest_snapshot()->extraction_x, mid_y, net_.latest_snapshot()->extraction_active});
    }

    for (const auto& pk : pickups_) {
        PickupVisualKind vk = PickupVisualKind::Ammo;
        if (pk.kind == net::NetPickupKind::Medkit) vk = PickupVisualKind::Medkit;
        else if (pk.kind == net::NetPickupKind::PainPills) vk = PickupVisualKind::Pills;
        else if (pk.kind == net::NetPickupKind::GrenadePack) vk = PickupVisualKind::Grenade;
        renderer_.submit_pickup({Vec3{pk.x, pk.y, 0.0f}, vk});
    }

    for (const auto& [_, ve] : entities_) {
        if (ve.cinematic_hidden) continue;
        if (!defeat_cinematic_.active() && !extraction_cinematic_.active() && !zone_clear_cinematic_.active() &&
            !match_over_settled_ && ve.state.kind == net::NetEntityKind::Soldier && ve.state.alive) {
            if (ve.state.downed) {
                const float bleed_frac = std::clamp(
                    ve.state.bleedout_timer / std::max(0.1f, registry_.gameplay_config().downed_bleedout_sec),
                    0.0f, 1.0f);
                const float revive_frac = std::clamp(ve.state.revive_progress, 0.0f, 1.0f);
                renderer_.submit_health_bar({ve.visual_pos, ve.height, bleed_frac, 0.0f, true, revive_frac});
            } else if (ve.state.health < ve.state.max_health - 0.5f) {
                const float frac =
                    ve.state.max_health > 0.0f ? std::clamp(ve.state.health / ve.state.max_health, 0.0f, 1.0f) : 0.0f;
                float temp_frac =
                    ve.state.max_health > 0.0f ? std::clamp(ve.state.temp_health / ve.state.max_health, 0.0f, 1.0f) : 0.0f;
                temp_frac = std::min(temp_frac, 1.0f - frac);
                renderer_.submit_health_bar({ve.visual_pos, ve.height, frac, temp_frac, false, 0.0f});
            }
        }

        const auto* set = anims_.get(ve.sprite_dir);
        if (!set) continue;
        if (const auto* clip = set->find_or_fallback(ve.anim.current_clip())) {
            const bool is_local = (ve.state.owner_player_id == net_.player_id());
            SDL_Color tint{255, 255, 255, 255};
            if (ve.state.downed) {
                tint = SDL_Color{255, 165, 165, 235};
            } else if (ve.state.smoke_stunned) {
                tint = SDL_Color{175, 195, 225, 255};
            }
            renderer_.submit_sprite({clip, ve.anim.current_frame(), ve.visual_pos, ve.base_scale, ve.half_d,
                                     ve.state.facing_right, ve.state.alive,
                                     ve.state.kind == net::NetEntityKind::Soldier ? 32.0f : 30.0f, 10.0f,
                                     ve.state.hit_flash, tint});
            if (ve.state.alive) {
                const SDL_Color dbg_col =
                    ve.state.kind == net::NetEntityKind::Soldier
                        ? (is_local ? SDL_Color{75, 255, 130, 220} : SDL_Color{90, 200, 255, 220})
                        : SDL_Color{255, 85, 95, 200};
                renderer_.submit_debug_box({FootprintBox{ve.visual_pos, ve.half_w, ve.half_d, ve.height}, dbg_col});
            }
        }
    }

    for (const auto& [_, vp] : projectiles_) {
        const ProjectileDef* pdef = registry_.find_projectile(net::net_projectile_id(vp.state.kind));
        const ProjectileDef fallback{};
        const ProjectileDef& pd = pdef ? *pdef : fallback;
        const SDL_Color col{pd.visual_color[0], pd.visual_color[1], pd.visual_color[2], pd.visual_color[3]};
        const ProjectileVisualKind vk = projectile_visual_kind_from_id(pd.visual_kind);
        const float rot_deg = pd.visual_rotates
                                  ? vp.age_sec * pd.visual_rotation_deg_per_sec * (vp.facing_right ? 1.0f : -1.0f)
                                  : 0.0f;
        renderer_.submit_projectile({vp.visual_pos, pd.visual_radius, col, true, vk, vp.facing_right, rot_deg});
    }

    if (extraction_cinematic_.active()) {
        const ProjectileDef* pdef = registry_.find_projectile("airstrike_bomb");
        const ProjectileDef fallback{};
        const ProjectileDef& pd = pdef ? *pdef : fallback;
        const SDL_Color col{pd.visual_color[0], pd.visual_color[1], pd.visual_color[2], pd.visual_color[3]};
        for (const auto& bomb : extraction_cinematic_.bombs()) {
            if (!bomb.spawned || bomb.detonated) continue;
            renderer_.submit_projectile(
                {bomb.pos, pd.visual_radius, col, true, ProjectileVisualKind::AirstrikeBomb, true, 0.0f});
        }
    }

    vfx_.submit(renderer_);

    renderer_.end_frame();
}

void MultiplayerScene::render_imgui(bool& wants_leave_match) {
    // Collect & sort squad soldiers deterministically (local player first, then by player_id)
    std::vector<ui::HudSoldierView> soldiers;
    for (const auto& [_, ve] : entities_) {
        if (ve.state.kind == net::NetEntityKind::Soldier) {
            soldiers.push_back({&ve.state, ve.visual_pos});
        }
    }
    std::sort(soldiers.begin(), soldiers.end(),
              [local_id = net_.player_id()](const ui::HudSoldierView& a, const ui::HudSoldierView& b) {
                  const bool a_local = (a.state->owner_player_id == local_id);
                  const bool b_local = (b.state->owner_player_id == local_id);
                  if (a_local != b_local) return a_local;
                  return a.state->owner_player_id < b.state->owner_player_id;
              });

    const float endgame_cinematic_elapsed =
        defeat_cinematic_.active()
            ? defeat_cinematic_.elapsed_sec()
            : (extraction_cinematic_.active()
                   ? extraction_cinematic_.elapsed_sec()
                   : (zone_clear_cinematic_.active() ? zone_clear_cinematic_.elapsed_sec() : -1.0f));
    hud_.render(registry_, textures_, renderer_, audio_, net_, camera_, match_id_, active_mode_, soldiers,
                charging_throw_, throw_charge_sec_, hud_state_, wants_leave_match, endgame_cinematic_elapsed);
}

} // namespace undying::client
