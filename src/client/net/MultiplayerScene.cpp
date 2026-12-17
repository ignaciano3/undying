#include "net/MultiplayerScene.hpp"
#include "world/CampaignGenerator.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <unordered_set>

namespace undying::client {

namespace {

constexpr float kMaxThrowChargeSec = 1.15f;

bool is_looping_anim(net::NetAnimState state) noexcept {
    return state == net::NetAnimState::Idle || state == net::NetAnimState::Walk || state == net::NetAnimState::Run ||
           state == net::NetAnimState::Protect;
}

struct PlayerDisplayInfo {
    std::string name;
    bool is_bot = false;
};

PlayerDisplayInfo lookup_player_info(const NetworkClient& net, std::uint32_t player_id) {
    PlayerDisplayInfo info;
    info.is_bot = net::is_bot_player_id(player_id);
    if (const auto& lobby = net.lobby_state()) {
        for (const auto& p : lobby->players) {
            if (p.player_id == player_id) {
                info.name = p.name;
                info.is_bot = info.is_bot || p.is_bot;
                return info;
            }
        }
    }
    info.name = "Player #" + std::to_string(player_id);
    return info;
}

std::string resolve_paused_by(const NetworkClient& net, std::uint32_t player_id) {
    if (player_id == net.player_id()) {
        return "You";
    }
    return lookup_player_info(net, player_id).name;
}

void draw_audio_controls(AudioManager& audio) {
    bool muted = audio.muted();
    if (ImGui::Checkbox("Mute Audio", &muted)) {
        audio.set_muted(muted);
    }
    float music_v = audio.music_volume();
    if (ImGui::SliderFloat("Music Volume", &music_v, 0.0f, 1.0f)) {
        audio.set_music_volume(music_v);
    }
    float sfx_v = audio.sfx_volume();
    if (ImGui::SliderFloat("SFX Volume", &sfx_v, 0.0f, 1.0f)) {
        audio.set_sfx_volume(sfx_v);
    }
}

} // namespace

MultiplayerScene::MultiplayerScene(const ContentRegistry& registry, TextureCache& textures, Renderer25D& renderer,
                                   AudioManager& audio, NetworkClient& net)
    : registry_(registry), textures_(textures), renderer_(renderer), audio_(audio), net_(net) {}

const SpriteAnimationSet* MultiplayerScene::get_anim_set(const std::string& sprite_dir) {
    if (sprite_dir.empty()) {
        return nullptr;
    }
    if (auto it = anim_sets_.find(sprite_dir); it != anim_sets_.end()) {
        return &it->second;
    }
    SpriteAnimationSet set;
    set.load_directory(textures_, sprite_dir);
    auto [it, _] = anim_sets_.emplace(sprite_dir, std::move(set));
    return &it->second;
}

const TextureEntry* MultiplayerScene::get_hud_icon(const std::string& relative_path) {
    if (auto it = hud_icons_.find(relative_path); it != hud_icons_.end()) {
        return it->second;
    }
    const TextureEntry* tex = nullptr;
    if (std::filesystem::exists(textures_.base_path() / relative_path)) {
        tex = textures_.load_trimmed(relative_path, SDL_SCALEMODE_NEAREST);
    }
    hud_icons_.emplace(relative_path, tex);
    return tex;
}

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
    glows_.clear();
    tracers_.clear();
    obstacles_.clear();
    camera_initialized_ = false;
    last_snapshot_counter_ = 0;
    pending_edge_flags_ = 0;
    charging_throw_ = false;
    throw_charge_sec_ = 0.0f;
    manual_mood_override_ = false;
    cheat_god_ui_ = false;
    cheat_inf_ammo_ui_ = false;
    has_active_map_ = false;

    if (base_map) {
        if (lobby.mode == net::GameMode::Campaign) {
            active_map_ =
                CampaignGenerator::generate(registry_, *base_map, lobby.seed, kDefaultCampaignMiddleChunks).stitched_map;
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

        for (const auto& obs_def : active_map_.obstacles) {
            VisualObstacle vo;
            vo.def = obs_def;
            vo.flat_on_ground = !obs_def.blocks_bullets;
            if (!active_map_.theme_dir.empty()) {
                const std::filesystem::path rel =
                    std::filesystem::path(active_map_.theme_dir) / "Bright" / (obs_def.kind + ".png");
                vo.texture = textures_.load_trimmed(rel, SDL_SCALEMODE_NEAREST);
            }
            obstacles_.push_back(vo);
        }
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
            show_inspector_ = !show_inspector_;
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
                    const auto* set = get_anim_set(ve.sprite_dir);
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
}

void MultiplayerScene::ingest_combat_events() {
    for (const auto& ev : net_.drain_combat_events()) {
        switch (ev.kind) {
            case net::CombatEventKind::Shot: {
                const bool piercing = (ev.flags & 1U) != 0;
                const bool rapid_smg = (ev.flags & 2U) != 0;
                const bool sidearm = (ev.flags & 4U) != 0;
                glows_.push_back({ev.pos, 54.0f, SDL_Color{255, 215, 110, 235}, 0.07f, 0.07f});
                tracers_.push_back({ev.pos, Vec3{ev.target_x, ev.pos.y, ev.pos.z},
                                    piercing ? SDL_Color{150, 235, 255, 235} : SDL_Color{255, 230, 145, 220}, 0.07f});
                camera_.add_trauma(piercing ? 0.22f : 0.10f);
                if (piercing) audio_.play_sfx("shot_sniper", 0.92f);
                else if (sidearm) audio_.play_sfx("shot_pistol", 0.72f);
                else if (rapid_smg) audio_.play_sfx("shot_smg", 0.62f);
                else audio_.play_sfx("shot_rifle", 0.78f);
                break;
            }
            case net::CombatEventKind::Hit: {
                const bool headshot = (ev.flags & 1U) != 0;
                const SDL_Color col = headshot ? SDL_Color{255, 235, 65, 255} : SDL_Color{255, 110, 80, 210};
                glows_.push_back({ev.pos, ev.radius > 1.0f ? ev.radius : (headshot ? 54.0f : 36.0f), col,
                                  headshot ? 0.16f : 0.09f, headshot ? 0.16f : 0.09f});
                if (headshot) {
                    camera_.add_trauma(0.14f);
                    audio_.play_sfx("headshot", 0.88f);
                } else {
                    audio_.play_sfx("hit", 0.52f);
                }
                break;
            }
            case net::CombatEventKind::Shove:
                camera_.add_trauma(0.14f);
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
                glows_.push_back({ev.pos, ev.radius * 0.95f, col, 0.28f, 0.28f});
                camera_.add_trauma(is_acid ? 0.16f : ((ev.flags & 1U) != 0 ? 0.55f : 0.45f));
                audio_.play_sfx(is_acid ? "venom_spit" : "explosion", is_acid ? 0.80f : 0.95f);
                break;
            }
            case net::CombatEventKind::SmokePop:
                glows_.push_back({ev.pos, ev.radius * 0.9f, SDL_Color{190, 210, 230, 180}, 0.35f, 0.35f});
                audio_.play_sfx("smoke_pop", 0.85f);
                break;
            case net::CombatEventKind::WitchScream:
                glows_.push_back({ev.pos, ev.radius, SDL_Color{255, 45, 70, 230}, 0.55f, 0.55f});
                camera_.add_trauma(0.50f);
                audio_.play_sfx("witch_scream", 1.0f);
                break;
            case net::CombatEventKind::VenomSpray:
                tracers_.push_back({ev.pos, Vec3{ev.target_x, ev.pos.y, ev.pos.z}, SDL_Color{80, 250, 100, 235}, 0.18f});
                glows_.push_back({ev.pos, 48.0f, SDL_Color{80, 250, 100, 210}, 0.18f, 0.18f});
                audio_.play_sfx("venom_spit", 0.82f);
                break;
            case net::CombatEventKind::GuardBlock:
                glows_.push_back({ev.pos, 38.0f, SDL_Color{140, 210, 255, 235}, 0.12f, 0.12f});
                audio_.play_sfx("guard_block", 0.85f);
                break;
            case net::CombatEventKind::Downed:
            case net::CombatEventKind::PinStart:
                glows_.push_back({ev.pos, 64.0f, SDL_Color{255, 50, 50, 220}, 0.30f, 0.30f});
                camera_.add_trauma(0.32f);
                audio_.play_sfx("downed", 0.90f);
                break;
            case net::CombatEventKind::Revived:
            case net::CombatEventKind::PinBreak:
            case net::CombatEventKind::HealUsed:
                glows_.push_back({ev.pos, 64.0f, SDL_Color{90, 255, 160, 220}, 0.28f, 0.28f});
                audio_.play_sfx("revive_heal", 0.85f);
                break;
            case net::CombatEventKind::PickupCollected:
                glows_.push_back({ev.pos, 48.0f, SDL_Color{255, 225, 110, 220}, 0.20f, 0.20f});
                audio_.play_sfx("pickup", 0.80f);
                break;
            case net::CombatEventKind::ExtractionStarted:
                glows_.push_back({ev.pos, 220.0f, SDL_Color{90, 255, 160, 235}, 0.65f, 0.65f});
                camera_.add_trauma(0.45f);
                audio_.play_sfx("extraction", 0.95f);
                break;
            default:
                break;
        }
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

    const bool is_paused =
        net_.latest_snapshot() && net_.latest_snapshot()->paused && !net_.latest_snapshot()->match_over;

    if (is_paused) {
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

    // Subtle automatic Bright <-> Pale atmosphere shift & dynamic combat music playlist driven by AI Director
    if (const auto& snap = net_.latest_snapshot()) {
        if (!manual_mood_override_) {
            const float target_pale = (snap->director_phase == net::DirectorPhase::Peak || snap->extraction_active)
                                          ? 0.62f
                                          : 0.08f;
            const float cur_pale = renderer_.mood_pale_blend();
            renderer_.set_mood_pale_blend(cur_pale + (target_pale - cur_pale) * std::min(1.0f, clamped_dt * 1.2f));
        }
        const std::string_view calm_playlist =
            (has_active_map_ && !active_map_.music_calm_playlist_id.empty())
                ? std::string_view(active_map_.music_calm_playlist_id)
                : std::string_view("default");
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

        if (const auto* set = get_anim_set(ve.sprite_dir)) {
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

    for (auto it = glows_.begin(); it != glows_.end();) {
        it->remaining -= clamped_dt;
        it = (it->remaining <= 0.0f) ? glows_.erase(it) : std::next(it);
    }
    for (auto it = tracers_.begin(); it != tracers_.end();) {
        it->remaining -= clamped_dt;
        it = (it->remaining <= 0.0f) ? tracers_.erase(it) : std::next(it);
    }
}

void MultiplayerScene::render() {
    renderer_.begin_frame(camera_);

    for (const auto& obs : obstacles_) {
        if (obs.texture) {
            renderer_.submit_obstacle({obs.texture, Vec3{obs.def.x, obs.def.y, 0.0f},
                                       obs.def.half_w, obs.def.half_d, obs.flat_on_ground});
        }
        renderer_.submit_debug_box({FootprintBox{Vec3{obs.def.x, obs.def.y, 0.0f}, obs.def.half_w, obs.def.half_d,
                                                 obs.flat_on_ground ? 12.0f : 72.0f},
                                    SDL_Color{255, 175, 50, 200}});
    }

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
        if (ve.state.kind == net::NetEntityKind::Soldier && ve.state.alive) {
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

        const auto* set = get_anim_set(ve.sprite_dir);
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
        SDL_Color col{150, 220, 90, 255};
        float rad = 7.0f;
        ProjectileVisualKind vk = ProjectileVisualKind::FragGrenade;
        float rot_deg = vp.age_sec * 360.0f * (vp.facing_right ? 1.0f : -1.0f);
        if (vp.state.kind == net::NetProjectileKind::AirstrikeBomb) {
            col = {255, 110, 50, 255};
            rad = 10.0f;
            vk = ProjectileVisualKind::AirstrikeBomb;
            rot_deg = 0.0f;
        } else if (vp.state.kind == net::NetProjectileKind::SmokeGrenade) {
            col = {185, 205, 225, 255};
            rad = 7.5f;
            vk = ProjectileVisualKind::SmokeGrenade;
        } else if (vp.state.kind == net::NetProjectileKind::VenomBall) {
            col = {85, 250, 95, 255};
            rad = 8.5f;
            vk = ProjectileVisualKind::VenomBall;
            rot_deg = 0.0f;
        }
        renderer_.submit_projectile({vp.visual_pos, rad, col, true, vk, vp.facing_right, rot_deg});
    }

    for (const auto& g : glows_) {
        const float ratio = std::clamp(g.remaining / std::max(0.001f, g.duration), 0.0f, 1.0f);
        SDL_Color c = g.color;
        c.a = static_cast<std::uint8_t>(static_cast<float>(g.color.a) * ratio);
        renderer_.submit_glow({g.pos, g.radius * (1.25f - 0.25f * ratio), c});
    }
    for (const auto& tr : tracers_) {
        renderer_.submit_tracer({tr.start, tr.end, tr.color, 3.0f});
    }

    renderer_.end_frame();
}

void MultiplayerScene::render_imgui(bool& wants_leave_match) {
    constexpr ImGuiWindowFlags kHudFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoMove;

    const ImVec2 vp_size = ImGui::GetMainViewport()->Size;
    const auto& snap = net_.latest_snapshot();

    // Collect & sort squad soldiers deterministically (local player first, then by player_id)
    std::vector<const VisualEntity*> soldiers;
    const net::NetEntityState* local_state = nullptr;
    const SoldierDef* local_sdef = nullptr;
    bool offscreen_left_alert = false;
    bool offscreen_right_alert = false;

    for (const auto& [_, ve] : entities_) {
        if (ve.state.kind != net::NetEntityKind::Soldier) continue;
        soldiers.push_back(&ve);
        if (ve.state.owner_player_id == net_.player_id()) {
            local_state = &ve.state;
            local_sdef = registry_.find_soldier_by_id(ve.state.content_id);
        }
        if (ve.state.downed || ve.state.pinned) {
            if (ve.visual_pos.x < camera_.x + 40.0f) offscreen_left_alert = true;
            if (ve.visual_pos.x > camera_.x + kVirtualWidth - 40.0f) offscreen_right_alert = true;
        }
    }
    std::sort(soldiers.begin(), soldiers.end(), [local_id = net_.player_id()](const VisualEntity* a, const VisualEntity* b) {
        const bool a_local = (a->state.owner_player_id == local_id);
        const bool b_local = (b->state.owner_player_id == local_id);
        if (a_local != b_local) return a_local;
        return a->state.owner_player_id < b->state.owner_player_id;
    });

    // 1. Top-Center Objective Banner
    ImGui::SetNextWindowPos(ImVec2(vp_size.x * 0.5f, 16.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.78f);
    ImGui::Begin("##ObjectiveBanner", nullptr, kHudFlags);
    ImGui::SetWindowFontScale(1.3f);
    if (snap) {
        if (active_mode_ == net::GameMode::ClearTheZone) {
            ImGui::Text("Clear the Zone  |  Remaining Infected: %u",
                        static_cast<unsigned>(snap->remaining_enemies));
        } else if (active_mode_ == net::GameMode::Survival) {
            ImGui::Text("Survival  |  Wave %u  |  Active Infected: %u",
                        static_cast<unsigned>(snap->wave_number), static_cast<unsigned>(snap->remaining_enemies));
        } else {
            if (snap->extraction_active) {
                ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f),
                                   "EXTRACTION INBOUND — HOLD OUT FOR %.1f s!", snap->extraction_timer);
            } else {
                ImGui::TextUnformatted("Campaign Progress:");
                ImGui::SameLine();
                ImGui::ProgressBar(snap->campaign_progress, ImVec2(220.0f, 18.0f));
            }
        }
        ImGui::SameLine();
        const ImVec4 phase_col = (snap->director_phase == net::DirectorPhase::Peak)
                                     ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
                                     : (snap->director_phase == net::DirectorPhase::Relax
                                            ? ImVec4(0.45f, 0.90f, 0.55f, 1.0f)
                                            : ImVec4(1.0f, 0.82f, 0.35f, 1.0f));
        ImGui::TextColored(phase_col, " [%s]", std::string(net::director_phase_name(snap->director_phase)).c_str());
    } else {
        ImGui::TextUnformatted("Awaiting Match State...");
    }
    ImGui::SetWindowFontScale(1.0f);
    ImGui::End();

    // 2. Top-Right Match Stats
    ImGui::SetNextWindowPos(ImVec2(vp_size.x - 16.0f, 16.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("##MatchStatsHUD", nullptr, kHudFlags);
    ImGui::Text("Match #%u  |  Ping: %u ms", match_id_, net_.ping_ms());
    ImGui::Text("Time: %.1fs  |  Kills: %u  |  Bullets: %u",
                snap ? snap->elapsed_sec : 0.0f,
                snap ? snap->kills : 0U,
                snap ? snap->bullets_fired : 0U);
    ImGui::End();

    // 3. Top-Left Squad Panel
    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("##SquadHUD", nullptr, kHudFlags);
    if (soldiers.empty()) {
        ImGui::TextDisabled("Deploying squad...");
    } else {
        const int max_downs = std::max(1, registry_.gameplay_config().max_downs_before_death);
        for (std::size_t i = 0; i < soldiers.size(); ++i) {
            const auto& ve = *soldiers[i];
            const auto* sdef = registry_.find_soldier_by_id(ve.state.content_id);
            const bool is_local = (ve.state.owner_player_id == net_.player_id());
            const PlayerDisplayInfo pinfo = lookup_player_info(net_, ve.state.owner_player_id);

            if (i > 0) {
                ImGui::Spacing();
            }

            std::string label;
            if (pinfo.is_bot) {
                label += "[AI] ";
            }
            label += pinfo.name;
            if (is_local) {
                label += " (You)";
            }

            ImGui::Text("%s — %s", label.c_str(), sdef ? sdef->display_name.c_str() : "Soldier");
            ImGui::SameLine();
            const ImVec4 downs_col = ve.state.downs_count > 0
                                         ? ImVec4(1.0f, 0.70f, 0.28f, 1.0f)
                                         : ImVec4(0.72f, 0.76f, 0.80f, 1.0f);
            ImGui::TextColored(downs_col, " [Downs %u/%d]", static_cast<unsigned>(ve.state.downs_count), max_downs);

            if (!ve.state.alive) {
                ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "DEAD");
            } else if (ve.state.downed) {
                ImGui::TextColored(ImVec4(1.0f, 0.30f, 0.30f, 1.0f), "DOWNED (%.1fs) — Hold E to Revive!",
                                   ve.state.bleedout_timer);
                if (ve.state.revive_progress > 0.01f) {
                    ImGui::ProgressBar(ve.state.revive_progress, ImVec2(170.0f, 14.0f), "Reviving");
                }
            } else {
                const float hp_frac =
                    ve.state.max_health > 0.0f ? std::clamp(ve.state.health / ve.state.max_health, 0.0f, 1.0f) : 0.0f;
                const ImVec4 hp_col = (hp_frac > 0.6f)
                                          ? ImVec4(0.24f, 0.80f, 0.34f, 1.0f)
                                          : (hp_frac > 0.3f ? ImVec4(0.92f, 0.76f, 0.22f, 1.0f)
                                                            : ImVec4(0.90f, 0.25f, 0.25f, 1.0f));
                char hp_buf[32];
                std::snprintf(hp_buf, sizeof(hp_buf), "%.0f / %.0f", ve.state.health, ve.state.max_health);
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, hp_col);
                ImGui::ProgressBar(hp_frac, ImVec2(170.0f, 16.0f), hp_buf);
                ImGui::PopStyleColor();

                if (ve.state.temp_health > 0.5f) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "+%.0f temp", ve.state.temp_health);
                }
                if (ve.state.pinned) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "PINNED!");
                }
            }
        }
    }
    ImGui::End();

    // 4. Bottom-Left Loadout Panel
    if (local_state && local_sdef) {
        auto draw_hud_icon = [](const TextureEntry* tex, float target_h) {
            if (!tex || !tex->texture || tex->width <= 0 || tex->height <= 0) {
                return false;
            }
            const float aspect = static_cast<float>(tex->width) / static_cast<float>(tex->height);
            const ImTextureID tid = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(tex->texture));
            ImGui::Image(tid, ImVec2(target_h * aspect, target_h));
            return true;
        };

        ImGui::SetNextWindowPos(ImVec2(16.0f, vp_size.y - 16.0f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.78f);
        ImGui::Begin("##LoadoutHUD", nullptr, kHudFlags);

        const WeaponDef* wdef = registry_.find_weapon(
            local_state->using_sidearm ? local_sdef->sidearm_weapon_id : local_sdef->primary_weapon_id);
        if (wdef) {
            if (draw_hud_icon(get_hud_icon("media/ui/weapon_" + wdef->id + ".png"), 30.0f)) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::AlignTextToFramePadding();
            }
        }
        ImGui::Text("Weapon [Q]: %s", wdef ? wdef->display_name.c_str() : "Weapon");

        const bool low_ammo =
            wdef && static_cast<float>(local_state->mag_ammo) <= static_cast<float>(wdef->magazine_capacity) * 0.25f;
        const std::string reserve_str =
            local_state->reserve_ammo < 0 ? "INF" : std::to_string(local_state->reserve_ammo);

        ImGui::SetWindowFontScale(1.6f);
        if (low_ammo) {
            ImGui::TextColored(ImVec4(1.0f, 0.30f, 0.30f, 1.0f), "%d / %s",
                               static_cast<int>(local_state->mag_ammo), reserve_str.c_str());
        } else {
            ImGui::Text("%d / %s", static_cast<int>(local_state->mag_ammo), reserve_str.c_str());
        }
        ImGui::SetWindowFontScale(1.0f);

        if (local_state->mag_ammo == 0) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.20f, 1.0f), "Press R to reload");
        }

        const TextureEntry* item_icon = nullptr;
        if (local_state->consumable == net::NetConsumableKind::Medkit) {
            item_icon = get_hud_icon("media/pickups/medkit.png");
        } else if (local_state->consumable == net::NetConsumableKind::PainPills) {
            item_icon = get_hud_icon("media/pickups/pain_pills.png");
        }
        if (draw_hud_icon(item_icon, 22.0f)) {
            ImGui::SameLine(0.0f, 6.0f);
        }
        ImGui::Text("Item [H]: %s", std::string(net::net_consumable_name(local_state->consumable)).c_str());

        const char* shove_status = local_state->shove_cooldown <= 0.05f ? "READY" : "Cooling";
        if (local_sdef->signature_skill_id == "airstrike") {
            const std::string strike_status =
                local_state->skill_cooldown <= 0.05f
                    ? "READY"
                    : (std::to_string(static_cast<int>(local_state->skill_cooldown) + 1) + "s");
            if (draw_hud_icon(get_hud_icon("media/projectiles/airstrike_bomb.png"), 22.0f)) {
                ImGui::SameLine(0.0f, 6.0f);
            }
            ImGui::Text("Airstrike [G]: %s  |  Shove [K/F]: %s", strike_status.c_str(), shove_status);
        } else {
            ImGui::TextUnformatted("Grenades [G | Tab/C]:");
            ImGui::SameLine(0.0f, 6.0f);
            if (draw_hud_icon(get_hud_icon("media/projectiles/frag_grenade.png"), 20.0f)) {
                ImGui::SameLine(0.0f, 4.0f);
            }
            const ImVec4 frag_col = !local_state->selected_smoke ? ImVec4(1.0f, 0.92f, 0.45f, 1.0f)
                                                                 : ImVec4(0.75f, 0.78f, 0.82f, 1.0f);
            ImGui::TextColored(frag_col, "%s%u", !local_state->selected_smoke ? ">" : "",
                               static_cast<unsigned>(local_state->frag_grenades));
            ImGui::SameLine(0.0f, 10.0f);
            if (draw_hud_icon(get_hud_icon("media/projectiles/smoke_grenade.png"), 20.0f)) {
                ImGui::SameLine(0.0f, 4.0f);
            }
            const ImVec4 smoke_col = local_state->selected_smoke ? ImVec4(0.65f, 0.88f, 1.0f, 1.0f)
                                                                 : ImVec4(0.75f, 0.78f, 0.82f, 1.0f);
            ImGui::TextColored(smoke_col, "%s%u", local_state->selected_smoke ? ">" : "",
                               static_cast<unsigned>(local_state->smoke_grenades));
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::Text("|  Shove [K/F]: %s", shove_status);
        }
        ImGui::End();
    }

    // 5. Bottom-Right Tiny Hint
    ImGui::SetNextWindowPos(ImVec2(vp_size.x - 16.0f, vp_size.y - 16.0f), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.65f);
    ImGui::Begin("##HudHint", nullptr, kHudFlags);
    ImGui::TextDisabled("ESC / P: Pause   |   F1: Dev Tools");
    ImGui::End();

    // Off-screen downed/pinned teammate alerts
    if (offscreen_left_alert) {
        ImGui::SetNextWindowPos(ImVec2(18.0f, vp_size.y * 0.5f), ImGuiCond_Always);
        ImGui::Begin("##OffLeft", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "<<< ALLY NEEDS HELP!");
        ImGui::End();
    }
    if (offscreen_right_alert) {
        ImGui::SetNextWindowPos(ImVec2(vp_size.x - 210.0f, vp_size.y * 0.5f), ImGuiCond_Always);
        ImGui::Begin("##OffRight", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "ALLY NEEDS HELP! >>>");
        ImGui::End();
    }

    // Pause Overlay
    if (snap && snap->paused && !snap->match_over) {
        ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), vp_size, IM_COL32(0, 0, 0, 115));

        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.94f);
        ImGui::Begin("GAME PAUSED", nullptr,
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

        const std::string paused_by = resolve_paused_by(net_, snap->paused_by_player_id);
        ImGui::Text("Paused by %s", paused_by.c_str());
        ImGui::Spacing();

        if (ImGui::Button("Resume", ImVec2(-1.0f, 38.0f))) {
            net_.set_paused(false);
        }
        if (ImGui::Button("Leave Match", ImVec2(-1.0f, 36.0f))) {
            wants_leave_match = true;
        }

        ImGui::SeparatorText("Audio");
        draw_audio_controls(audio_);

        ImGui::SeparatorText("Controls");
        ImGui::BulletText("WASD / Arrows: Move");
        ImGui::BulletText("Shift: Sprint");
        ImGui::BulletText("Space / J: Shoot");
        ImGui::BulletText("R: Reload");
        ImGui::BulletText("Q: Switch Weapon");
        ImGui::BulletText("K / F: Shove");
        ImGui::BulletText("G: Hold & Release Grenade / Airstrike");
        ImGui::BulletText("Tab / C: Cycle Grenade");
        ImGui::BulletText("E: Pickup / Revive / Heal Ally");
        ImGui::BulletText("H: Use Medkit / Pills");
        ImGui::BulletText("ESC / P: Pause");
        ImGui::BulletText("F1: Dev Tools");
        ImGui::BulletText("F2: Hitboxes");

        ImGui::End();
    }

    // Victory / Squad Wipe + Survival Leaderboards Summary
    if (snap && snap->match_over) {
        const auto& res = net_.match_result();
        const bool is_survival = (active_mode_ == net::GameMode::Survival);
        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(760.0f, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.94f);
        ImGui::Begin("##MatchOver", nullptr,
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoTitleBar);
        if (snap->victory) {
            ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f),
                               active_mode_ == net::GameMode::Campaign ? "VICTORY — EXTRACTED SAFELY!"
                                                                       : "VICTORY — ZONE CLEARED!");
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.30f, 0.30f, 1.0f),
                               is_survival ? "SURVIVAL RUN ENDED" : "SQUAD WIPED — DEFEAT");
        }
        ImGui::Separator();
        const char* time_label = is_survival ? "Time Survived" : (snap->victory ? "Clear Time" : "Time Elapsed");
        ImGui::Text("%s: %.1fs%s   |   Infected Killed: %u%s   |   Bullets Fired: %u%s",
                    time_label, snap->elapsed_sec,
                    (res && res->rank_time > 0) ? (" (#" + std::to_string(res->rank_time) + ")").c_str() : "",
                    snap->kills,
                    (res && res->rank_kills > 0) ? (" (#" + std::to_string(res->rank_kills) + ")").c_str() : "",
                    snap->bullets_fired,
                    (res && res->rank_bullets > 0) ? (" (#" + std::to_string(res->rank_bullets) + ")").c_str() : "");

        if (!is_survival && !snap->victory) {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.32f, 1.0f),
                               "Defeat — Finish the level to qualify for the %s leaderboard.",
                               std::string(net::game_mode_name(active_mode_)).c_str());
        }

        if (res) {
            const auto& mode_lb = res->leaderboards.for_mode(active_mode_);
            const std::string header = std::string(net::game_mode_name(active_mode_)) +
                                       (is_survival ? " Leaderboard (Top 5)" : " Victories Leaderboard (Top 5)");
            ImGui::Spacing();
            ImGui::SeparatorText(header.c_str());
            if (mode_lb.top_time.empty()) {
                ImGui::TextDisabled(is_survival ? "No Survival runs recorded yet."
                                                : "No victorious runs recorded for this mode yet.");
            } else {
                auto draw_board = [](const char* title, const std::vector<net::LeaderboardEntry>& entries, int col_kind) {
                    ImGui::TextUnformatted(title);
                    if (ImGui::BeginTable(title, 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
                        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 24.0f);
                        ImGui::TableSetupColumn("Squad");
                        ImGui::TableSetupColumn(col_kind == 0 ? "Time" : (col_kind == 1 ? "Kills" : "Bullets"),
                                                ImGuiTableColumnFlags_WidthFixed, 68.0f);
                        ImGui::TableHeadersRow();
                        for (std::size_t i = 0; i < entries.size(); ++i) {
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            ImGui::Text("%zu", i + 1);
                            ImGui::TableSetColumnIndex(1);
                            ImGui::TextUnformatted(entries[i].squad_names.c_str());
                            ImGui::TableSetColumnIndex(2);
                            if (col_kind == 0) ImGui::Text("%.1fs", entries[i].elapsed_sec);
                            else if (col_kind == 1) ImGui::Text("%u", entries[i].kills);
                            else ImGui::Text("%u", entries[i].bullets_fired);
                        }
                        ImGui::EndTable();
                    }
                };
                const char* time_board_title =
                    is_survival ? "Longest Survival"
                                : (active_mode_ == net::GameMode::Campaign ? "Fastest Extraction" : "Fastest Clear");
                if (ImGui::BeginTable("LbGrid", 3)) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    draw_board(time_board_title, mode_lb.top_time, 0);
                    ImGui::TableSetColumnIndex(1);
                    draw_board("Top Infected Killed", mode_lb.top_kills, 1);
                    ImGui::TableSetColumnIndex(2);
                    draw_board("Top Bullets Fired", mode_lb.top_bullets, 2);
                    ImGui::EndTable();
                }
            }
        }

        ImGui::Spacing();
        if (ImGui::Button("Return to Server Browser", ImVec2(-1.0f, 38.0f))) {
            wants_leave_match = true;
        }
        ImGui::End();
    }

    if (charging_throw_) {
        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(ImVec2(center.x - 110.0f, center.y + 180.0f), ImGuiCond_Always);
        ImGui::Begin("##MpThrowCharge", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::TextUnformatted("Grenade Throw Charge");
        ImGui::ProgressBar(throw_charge_sec_ / kMaxThrowChargeSec, ImVec2(200.0f, 16.0f));
        ImGui::End();
    }

    if (show_inspector_) {
        ImGui::SetNextWindowPos(ImVec2(16.0f, 175.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.88f);
        ImGui::Begin("Match Controls & Developer Tools (F1)", &show_inspector_, ImGuiWindowFlags_AlwaysAutoResize);

        ImGui::SeparatorText("2.5D Display & Audio");
        float pale = renderer_.mood_pale_blend();
        if (ImGui::SliderFloat("Bright <-> Pale Mood", &pale, 0.0f, 1.0f)) {
            manual_mood_override_ = true;
            renderer_.set_mood_pale_blend(pale);
        }
        bool fg = renderer_.foreground_occluders_enabled();
        if (ImGui::Checkbox("Foreground Parallax Occluders", &fg)) {
            renderer_.set_foreground_occluders_enabled(fg);
        }
        ImGui::Checkbox("Vertical Camera Follow", &camera_.vertical_follow_enabled);
        bool dbg = renderer_.debug_overlay();
        if (ImGui::Checkbox("Debug Footprints (F2)", &dbg)) {
            renderer_.set_debug_overlay(dbg);
        }
        draw_audio_controls(audio_);

        ImGui::SeparatorText("Developer / QA Cheats");
        if (!net_.server_cheats_enabled()) {
            ImGui::TextDisabled("Cheats disabled on server (enable_cheats: false).");
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.32f, 1.0f),
                               "Server cheats active (cheated runs are unranked).");
            if (ImGui::Checkbox("God Mode (No Damage)", &cheat_god_ui_)) {
                net_.send_cheat({net::CheatAction::ToggleGodMode, "", 0});
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Infinite Ammo & Zero CD", &cheat_inf_ammo_ui_)) {
                net_.send_cheat({net::CheatAction::ToggleInfiniteAmmo, "", 0});
            }

            if (ImGui::Button("Set HP = 1")) {
                net_.send_cheat({net::CheatAction::SetHealthOne, "", 0});
            }
            ImGui::SameLine();
            if (ImGui::Button("Full Heal / Revive")) {
                net_.send_cheat({net::CheatAction::HealFull, "", 0});
            }
            ImGui::SameLine();
            if (ImGui::Button("Kill All Infected")) {
                net_.send_cheat({net::CheatAction::KillAllEnemies, "", 0});
            }

            if (!registry_.enemies().empty()) {
                cheat_enemy_idx_ = std::clamp(cheat_enemy_idx_, 0, static_cast<int>(registry_.enemies().size()) - 1);
                const auto& cur_e = registry_.enemies()[static_cast<std::size_t>(cheat_enemy_idx_)];
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::BeginCombo("##CheatEnemy", cur_e.display_name.c_str())) {
                    for (std::size_t i = 0; i < registry_.enemies().size(); ++i) {
                        if (ImGui::Selectable(registry_.enemies()[i].display_name.c_str(),
                                              static_cast<int>(i) == cheat_enemy_idx_)) {
                            cheat_enemy_idx_ = static_cast<int>(i);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (ImGui::Button("Spawn Enemy Ahead")) {
                    net_.send_cheat({net::CheatAction::SpawnEnemy,
                                     registry_.enemies()[static_cast<std::size_t>(cheat_enemy_idx_)].id, 0});
                }
            }

            ImGui::TextUnformatted("Spawn Supply:");
            ImGui::SameLine();
            if (ImGui::SmallButton("Ammo")) {
                net_.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::AmmoCrate)});
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Medkit")) {
                net_.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::Medkit)});
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Pills")) {
                net_.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::PainPills)});
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Grenades")) {
                net_.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::GrenadePack)});
            }

            if (ImGui::Button(active_mode_ == net::GameMode::Campaign ? "Start Extraction Now"
                                                                      : "Trigger Horde Peak")) {
                net_.send_cheat({net::CheatAction::TriggerExtraction, "", 0});
            }
        }

        ImGui::Separator();
        if (ImGui::Button("Leave Match & Return to Lobby")) {
            wants_leave_match = true;
        }
        ImGui::End();
    }
}

} // namespace undying::client
