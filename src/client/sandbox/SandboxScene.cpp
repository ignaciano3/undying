#include "sandbox/SandboxScene.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace undying::client {

namespace {

constexpr float kGravityZ = 980.0f;
constexpr float kMaxThrowChargeSec = 1.15f;

} // namespace

SandboxScene::SandboxScene(const ContentRegistry& registry, TextureCache& textures, Renderer25D& renderer,
                           AudioManager& audio)
    : registry_(registry), textures_(textures), renderer_(renderer), audio_(audio) {}

void SandboxScene::initialize() {
    if (!registry_.maps().empty()) {
        load_map(0);
    }
    if (!registry_.soldiers().empty()) {
        select_soldier(0);
    }
    spawn_demo_infected();
}

const SpriteAnimationSet* SandboxScene::get_anim_set(const std::string& sprite_dir) {
    if (auto it = anim_sets_.find(sprite_dir); it != anim_sets_.end()) {
        return &it->second;
    }
    SpriteAnimationSet set;
    set.load_directory(textures_, sprite_dir);
    auto [it, _] = anim_sets_.emplace(sprite_dir, std::move(set));
    return &it->second;
}

void SandboxScene::load_map(std::size_t map_index) {
    if (map_index >= registry_.maps().size()) {
        return;
    }
    active_map_index_ = map_index;
    active_map_ = &registry_.maps()[map_index];

    renderer_.set_map(*active_map_, registry_.gameplay_config());
    camera_.map_width = active_map_->width;
    camera_.road_y_min = active_map_->road_y_min;
    camera_.road_y_max = active_map_->road_y_max;
    camera_.circular_wrap = active_map_->circular_wrap;
    camera_.x = 0.0f;
    camera_.y = 0.0f;

    obstacles_.clear();
    for (const auto& obs_def : active_map_->obstacles) {
        SandboxObstacle obs;
        obs.def = obs_def;
        obs.flat_on_ground = !obs_def.blocks_bullets;
        if (!active_map_->theme_dir.empty()) {
            const std::filesystem::path rel =
                std::filesystem::path(active_map_->theme_dir) / "Bright" / (obs_def.kind + ".png");
            obs.texture = textures_.load_trimmed(rel, SDL_SCALEMODE_NEAREST);
        }
        obstacles_.push_back(obs);
    }

    audio_.play_playlist(active_map_->music_calm_playlist_id);

    // Ensure player & enemies are never trapped inside obstacles after switching maps
    if (player_.pos.x > 1.0f) {
        player_.pos = find_clear_spawn(player_.pos, player_.half_w, player_.half_d, player_.height);
    }
    if (!enemies_.empty()) {
        spawn_demo_infected();
    }
}

void SandboxScene::select_soldier(std::size_t soldier_index) {
    if (soldier_index >= registry_.soldiers().size()) {
        return;
    }
    active_soldier_index_ = soldier_index;
    active_soldier_ = &registry_.soldiers()[soldier_index];
    active_weapon_ = registry_.find_weapon(active_soldier_->primary_weapon_id);

    const Vec3 keep_pos = (player_.pos.x > 1.0f)
                              ? player_.pos
                              : Vec3{1400.0f, active_map_ ? (active_map_->road_y_min + active_map_->road_y_max) * 0.5f : 980.0f, 0.0f};

    player_ = SandboxActor{};
    player_.def_id = active_soldier_->id;
    player_.is_player = true;
    player_.pos = find_clear_spawn(keep_pos, active_soldier_->footprint_half_w, active_soldier_->footprint_half_d,
                                   active_soldier_->height);
    player_.half_w = active_soldier_->footprint_half_w;
    player_.half_d = active_soldier_->footprint_half_d;
    player_.height = active_soldier_->height;
    player_.base_scale = 2.05f;
    player_.health = active_soldier_->max_health;
    player_.max_health = active_soldier_->max_health;
    player_.anim.play("Idle", true);

    if (active_weapon_) {
        mag_ammo_ = active_weapon_->magazine_capacity;
        reserve_ammo_ = active_weapon_->max_reserve_ammo;
    }
    if (active_map_) {
        camera_.x = std::clamp(player_.pos.x - kVirtualWidth * 0.5f, 0.0f,
                               std::max(0.0f, active_map_->width - kVirtualWidth));
        camera_.y = camera_.desired_y_for(player_.pos.y);
    }
    get_anim_set(active_soldier_->sprite_dir);
}

void SandboxScene::spawn_demo_infected() {
    enemies_.clear();
    if (!active_map_ || registry_.enemies().empty()) {
        return;
    }

    const float road_span = std::max(0.0f, active_map_->road_y_max - active_map_->road_y_min);
    const float road_min = active_map_->road_y_min + std::min(14.0f, road_span * 0.10f);
    const float road_max = std::max(road_min, active_map_->road_y_max - std::min(72.0f, road_span * 0.25f));
    const float span_y = road_max - road_min;

    // Place a diverse showcase of every registered infected type across varied depths
    const std::size_t count = registry_.enemies().size();
    for (std::size_t i = 0; i < count * 3; ++i) {
        const auto& def = registry_.enemies()[i % count];
        const auto* set = get_anim_set(def.sprite_dir);
        const auto* idle = set ? set->find_or_fallback("Idle") : nullptr;

        SandboxActor enemy;
        enemy.def_id = def.id;
        enemy.is_player = false;
        const Vec3 desired{
            420.0f + static_cast<float>(i) * 340.0f,
            road_min + span_y * (static_cast<float>((i * 37) % 100) / 100.0f),
            0.0f
        };
        enemy.pos = find_clear_spawn(desired, def.footprint_half_w, def.footprint_half_d, def.height);
        enemy.patrol_origin_x = enemy.pos.x;
        enemy.half_w = def.footprint_half_w;
        enemy.half_d = def.footprint_half_d;
        enemy.height = def.height;
        // Scale 96px sheets up slightly so human proportions match 128px sheets naturally
        enemy.base_scale = (idle && idle->frame_size <= 96) ? 2.15f : 2.0f;
        enemy.facing_right = false;
        enemy.health = def.max_health;
        enemy.max_health = def.max_health;
        enemy.ai_timer = 1.0f + static_cast<float>(i % 4) * 0.7f;
        enemy.anim.play("Idle", true);
        enemies_.push_back(std::move(enemy));
    }
}

bool SandboxScene::collides_any_obstacle(const FootprintBox& box) const noexcept {
    for (const auto& obs : obstacles_) {
        const FootprintBox obs_box{
            Vec3{obs.def.x, obs.def.y, 0.0f}, obs.def.half_w, obs.def.half_d, obs.flat_on_ground ? 12.0f : 72.0f};
        if (box.collides_with(obs_box)) {
            return true;
        }
    }
    return false;
}

Vec3 SandboxScene::find_clear_spawn(Vec3 desired, float half_w, float half_d, float height) const noexcept {
    if (!active_map_) {
        return desired;
    }
    const float min_x = 64.0f;
    const float max_x = std::max(min_x, active_map_->width - 64.0f);
    desired.x = std::clamp(desired.x, min_x, max_x);
    desired.y = std::clamp(desired.y, active_map_->road_y_min, active_map_->road_y_max);

    if (!collides_any_obstacle(FootprintBox{desired, half_w + 8.0f, half_d + 6.0f, height})) {
        return desired;
    }

    // Search outward in alternating X/Y offsets until a clean obstacle-free spot is found
    for (int step = 1; step <= 16; ++step) {
        const float dx = static_cast<float>(step) * 32.0f;
        const float dy = static_cast<float>(step) * 18.0f;
        const Vec3 candidates[] = {
            {desired.x, std::clamp(desired.y + dy, active_map_->road_y_min, active_map_->road_y_max), desired.z},
            {desired.x, std::clamp(desired.y - dy, active_map_->road_y_min, active_map_->road_y_max), desired.z},
            {std::clamp(desired.x - dx, min_x, max_x), desired.y, desired.z},
            {std::clamp(desired.x + dx, min_x, max_x), desired.y, desired.z},
            {std::clamp(desired.x - dx, min_x, max_x),
             std::clamp(desired.y + dy, active_map_->road_y_min, active_map_->road_y_max), desired.z},
            {std::clamp(desired.x + dx, min_x, max_x),
             std::clamp(desired.y - dy, active_map_->road_y_min, active_map_->road_y_max), desired.z},
        };
        for (const Vec3& c : candidates) {
            if (!collides_any_obstacle(FootprintBox{c, half_w + 8.0f, half_d + 6.0f, height})) {
                return c;
            }
        }
    }
    return desired;
}

void SandboxScene::move_actor_with_collisions(SandboxActor& actor, float dx, float dy) {
    if (!active_map_) {
        return;
    }

    // Axis-separated movement so players slide cleanly around craters and barricades
    Vec3 next_x = actor.pos;
    next_x.x += dx;
    if (active_map_->circular_wrap) {
        next_x.x = wrap_x(next_x.x, active_map_->width);
    } else {
        next_x.x = std::clamp(next_x.x, 48.0f, active_map_->width - 48.0f);
    }
    if (!collides_any_obstacle(FootprintBox{next_x, actor.half_w, actor.half_d, actor.height})) {
        actor.pos.x = next_x.x;
    }

    Vec3 next_y = actor.pos;
    next_y.y = std::clamp(next_y.y + dy, active_map_->road_y_min, active_map_->road_y_max);
    if (!collides_any_obstacle(FootprintBox{next_y, actor.half_w, actor.half_d, actor.height})) {
        actor.pos.y = next_y.y;
    }
}

void SandboxScene::handle_event(const SDL_Event& event) {
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        if (event.key.key == SDLK_F1) {
            show_inspector_ = !show_inspector_;
        } else if (event.key.key == SDLK_F2) {
            renderer_.set_debug_overlay(!renderer_.debug_overlay());
        } else if (event.key.key == SDLK_R) {
            trigger_reload();
        } else if (event.key.key == SDLK_K || event.key.key == SDLK_F) {
            trigger_shove();
        } else if (event.key.key == SDLK_G) {
            if (active_soldier_ && active_soldier_->signature_skill_id == "airstrike") {
                trigger_grenade_or_airstrike(1.0f);
            } else {
                charging_throw_ = true;
                throw_charge_sec_ = 0.0f;
            }
        } else if (event.key.key == SDLK_1 && registry_.soldiers().size() >= 1) {
            select_soldier(0);
        } else if (event.key.key == SDLK_2 && registry_.soldiers().size() >= 2) {
            select_soldier(1);
        } else if (event.key.key == SDLK_3 && registry_.soldiers().size() >= 3) {
            select_soldier(2);
        }
    } else if (event.type == SDL_EVENT_KEY_UP) {
        if (event.key.key == SDLK_G && charging_throw_) {
            const float ratio = std::clamp(throw_charge_sec_ / kMaxThrowChargeSec, 0.0f, 1.0f);
            charging_throw_ = false;
            throw_charge_sec_ = 0.0f;
            trigger_grenade_or_airstrike(ratio);
        }
    }
}

void SandboxScene::trigger_shoot() {
    if (!active_soldier_ || !active_weapon_ || fire_cooldown_ > 0.0f || player_.action_lock_timer > 0.0f) {
        return;
    }
    if (mag_ammo_ <= 0) {
        trigger_reload();
        return;
    }

    --mag_ammo_;
    fire_cooldown_ = active_weapon_->fire_cooldown_sec;
    player_.action_lock_timer = std::min(0.22f, active_weapon_->fire_cooldown_sec);
    player_.anim.play("Shot_1", false, 18.0f, true);
    audio_.play_sfx(active_weapon_->sfx_shot);
    camera_.add_trauma(active_weapon_->pierces_targets ? 0.24f : 0.12f);

    const float dir = player_.facing_right ? 1.0f : -1.0f;
    const Vec3 muzzle{player_.pos.x + dir * 56.0f, player_.pos.y, 64.0f};
    glows_.push_back({muzzle, 54.0f, SDL_Color{255, 215, 110, 235}, 0.07f, 0.07f});

    // Collect depth-aligned targets in facing direction sorted by distance
    struct HitCandidate {
        SandboxActor* enemy = nullptr;
        float dist = 0.0f;
        bool headshot = false;
    };
    std::vector<HitCandidate> candidates;
    const FootprintBox player_box = player_.footprint();

    for (auto& enemy : enemies_) {
        if (!enemy.alive) {
            continue;
        }
        const float dx = (enemy.pos.x - player_.pos.x) * dir;
        if (dx < 0.0f || dx > active_weapon_->max_range) {
            continue;
        }
        const FootprintBox ebox = enemy.footprint();
        if (player_box.aligned_in_depth(ebox)) {
            candidates.push_back({&enemy, dx, false});
        } else if (player_box.aligned_for_headshot(ebox)) {
            candidates.push_back({&enemy, dx, true});
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const HitCandidate& a, const HitCandidate& b) { return a.dist < b.dist; });

    const float map_w = active_map_ ? active_map_->width : 4800.0f;
    float end_x = std::clamp(player_.pos.x + dir * active_weapon_->max_range, 0.0f, map_w);
    float dmg_mult = 1.0f;
    for (const auto& cand : candidates) {
        float dist_factor = 1.0f;
        if (cand.dist > active_weapon_->close_range) {
            const float t = std::clamp((cand.dist - active_weapon_->close_range) /
                                           std::max(1.0f, active_weapon_->max_range - active_weapon_->close_range),
                                       0.0f, 1.0f);
            dist_factor = 1.0f + (active_weapon_->long_range_damage_multiplier - 1.0f) * t;
        }

        const float dealt = active_weapon_->damage * dist_factor * dmg_mult * (cand.headshot ? 2.0f : 1.0f);
        cand.enemy->health -= dealt;
        cand.enemy->hit_flash = 1.0f;
        cand.enemy->vel.x += dir * (active_weapon_->pierces_targets ? 220.0f : 110.0f);

        if (cand.enemy->health <= 0.0f) {
            cand.enemy->alive = false;
            cand.enemy->anim.play("Dead", false, 9.0f, true);
        } else {
            cand.enemy->anim.play("Hurt", false, 14.0f, true);
            cand.enemy->action_lock_timer = 0.25f;
        }

        glows_.push_back({Vec3{cand.enemy->pos.x, cand.enemy->pos.y, cand.headshot ? 104.0f : 58.0f},
                          cand.headshot ? 52.0f : 36.0f,
                          cand.headshot ? SDL_Color{255, 235, 65, 255} : SDL_Color{255, 110, 80, 210},
                          cand.headshot ? 0.16f : 0.09f, cand.headshot ? 0.16f : 0.09f});
        audio_.play_sfx(cand.headshot ? "headshot" : "hit", cand.headshot ? 0.88f : 0.52f);

        if (!active_weapon_->pierces_targets) {
            end_x = cand.enemy->pos.x;
            break;
        }
        dmg_mult *= active_weapon_->pierce_falloff;
    }

    tracers_.push_back({muzzle, Vec3{end_x, player_.pos.y, 64.0f},
                        active_weapon_->pierces_targets ? SDL_Color{150, 235, 255, 235} : SDL_Color{255, 230, 145, 220},
                        0.07f});
}

void SandboxScene::trigger_reload() {
    if (!active_weapon_ || player_.action_lock_timer > 0.0f) {
        return;
    }
    if (mag_ammo_ >= active_weapon_->magazine_capacity) {
        return;
    }
    const int needed = active_weapon_->magazine_capacity - mag_ammo_;
    if (reserve_ammo_ == 0) {
        return;
    }
    if (reserve_ammo_ > 0) {
        const int take = std::min(needed, reserve_ammo_);
        mag_ammo_ += take;
        reserve_ammo_ -= take;
    } else {
        mag_ammo_ = active_weapon_->magazine_capacity;
    }
    player_.action_lock_timer = std::min(1.1f, active_weapon_->reload_time_sec * 0.55f);
    player_.anim.play("Recharge", false, 11.0f, true);
    audio_.play_sfx(active_weapon_->sfx_reload);
}

void SandboxScene::trigger_shove() {
    if (shove_cooldown_ > 0.0f || player_.action_lock_timer > 0.0f) {
        return;
    }
    const auto& gp = registry_.gameplay_config();
    shove_cooldown_ = gp.shove_cooldown_sec;
    player_.action_lock_timer = std::min(0.26f, gp.shove_cooldown_sec * 0.8f);
    player_.anim.play("Attack", false, 16.0f, true);
    camera_.add_trauma(0.18f);
    audio_.play_sfx("shove", 0.85f);

    const float dir = player_.facing_right ? 1.0f : -1.0f;
    for (auto& enemy : enemies_) {
        if (!enemy.alive) {
            continue;
        }
        const float dx = (enemy.pos.x - player_.pos.x) * dir;
        const float dy = std::abs(enemy.pos.y - player_.pos.y);
        if (dx >= -20.0f && dx <= 145.0f && dy <= 52.0f) {
            enemy.health -= gp.shove_damage;
            enemy.vel.x += dir * gp.shove_knockback * 3.0f;
            enemy.hit_flash = 0.9f;
            if (enemy.health <= 0.0f) {
                enemy.alive = false;
                enemy.anim.play("Dead", false, 9.0f, true);
            } else {
                enemy.anim.play("Hurt", false, 12.0f, true);
                enemy.action_lock_timer = 0.45f;
            }
        }
    }
}

void SandboxScene::trigger_grenade_or_airstrike(float charge_ratio) {
    if (!active_soldier_ || skill_cooldown_ > 0.0f) {
        return;
    }
    player_.action_lock_timer = 0.42f;
    player_.anim.play("Grenade", false, 14.0f, true);

    if (active_soldier_->signature_skill_id == "airstrike") {
        skill_cooldown_ = 4.0f; // Fast sandbox cooldown for testing
        camera_.add_trauma(0.35f);
        // Drop 6 ordnance shells across the visible street outside a safe radius around the player
        for (int i = 0; i < 6; ++i) {
            const float drop_x = camera_.x + 180.0f + static_cast<float>(i) * 300.0f;
            if (std::abs(drop_x - player_.pos.x) < 170.0f) {
                continue;
            }
            const float drop_y = active_map_
                                     ? active_map_->road_y_min +
                                           (active_map_->road_y_max - active_map_->road_y_min) *
                                               (0.2f + 0.65f * static_cast<float>((i * 41) % 100) / 100.0f)
                                     : 980.0f;
            ArcProjectile bomb;
            bomb.pos = Vec3{drop_x, drop_y, 760.0f + static_cast<float>(i) * 115.0f};
            bomb.vel = Vec3{0.0f, 0.0f, -140.0f};
            bomb.is_airstrike = true;
            bomb.blast_rx = 180.0f;
            bomb.blast_ry = 72.0f;
            bomb.damage = 95.0f;
            projectiles_.push_back(bomb);
        }
        return;
    }

    skill_cooldown_ = 1.2f;
    const float dir = player_.facing_right ? 1.0f : -1.0f;
    const float speed_x = 240.0f + charge_ratio * 460.0f;
    const float speed_z = 360.0f + charge_ratio * 220.0f;

    ArcProjectile gren;
    gren.pos = Vec3{player_.pos.x + dir * 24.0f, player_.pos.y, 68.0f};
    gren.vel = Vec3{dir * speed_x, 0.0f, speed_z};
    gren.is_airstrike = false;
    projectiles_.push_back(gren);
}

void SandboxScene::detonate_projectile(const ArcProjectile& proj) {
    camera_.add_trauma(proj.is_airstrike ? 0.55f : 0.45f);
    audio_.play_sfx("explosion", 0.95f);
    glows_.push_back({Vec3{proj.pos.x, proj.pos.y, 26.0f}, proj.blast_rx * 0.95f,
                      SDL_Color{255, 165, 55, 255}, 0.28f, 0.28f});

    for (auto& enemy : enemies_) {
        if (!enemy.alive) {
            continue;
        }
        if (enemy.footprint().within_elliptical_aoe(proj.pos.x, proj.pos.y, proj.blast_rx, proj.blast_ry)) {
            enemy.health -= proj.damage;
            enemy.hit_flash = 1.0f;
            const float push_dir = (enemy.pos.x >= proj.pos.x) ? 1.0f : -1.0f;
            enemy.vel.x += push_dir * 280.0f;
            enemy.vel.z = 260.0f;
            if (enemy.health <= 0.0f) {
                enemy.alive = false;
                enemy.anim.play("Dead", false, 9.0f, true);
            } else {
                enemy.anim.play("Hurt", false, 14.0f, true);
                enemy.action_lock_timer = 0.4f;
            }
        }
    }
}

void SandboxScene::update(float dt) {
    const float clamped_dt = std::clamp(dt, 0.0f, 0.05f);
    renderer_.update_ambient(clamped_dt);

    fire_cooldown_ = std::max(0.0f, fire_cooldown_ - clamped_dt);
    shove_cooldown_ = std::max(0.0f, shove_cooldown_ - clamped_dt);
    skill_cooldown_ = std::max(0.0f, skill_cooldown_ - clamped_dt);
    player_.action_lock_timer = std::max(0.0f, player_.action_lock_timer - clamped_dt);
    player_.hit_flash = std::max(0.0f, player_.hit_flash - clamped_dt * 4.5f);

    if (charging_throw_) {
        throw_charge_sec_ = std::min(kMaxThrowChargeSec, throw_charge_sec_ + clamped_dt);
    }

    // Keyboard polling for smooth 8-way belt-scroller movement (ignore if ImGui is typing)
    const bool ui_wants_kb = ImGui::GetIO().WantCaptureKeyboard;
    const bool* keys = SDL_GetKeyboardState(nullptr);

    float move_x = 0.0f;
    float move_y = 0.0f;
    bool sprinting = false;
    bool shooting = false;
    bool shoving = false;

    if (!ui_wants_kb) {
        if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT]) move_x -= 1.0f;
        if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT]) move_x += 1.0f;
        if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) move_y -= 1.0f;
        if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN]) move_y += 1.0f;
        sprinting = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT] ||
                    ((SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
        shooting = keys[SDL_SCANCODE_J] || keys[SDL_SCANCODE_SPACE];
        shoving = keys[SDL_SCANCODE_K] || keys[SDL_SCANCODE_F];
    }

    if (shoving) {
        trigger_shove();
    } else if (shooting && !sprinting) {
        trigger_shoot();
    }

    const bool moving = (move_x != 0.0f || move_y != 0.0f);
    if (moving && active_soldier_) {
        const float len = std::hypot(move_x, move_y);
        move_x /= len;
        move_y /= len;
        if (move_x > 0.05f) player_.facing_right = true;
        if (move_x < -0.05f) player_.facing_right = false;

        const float speed = sprinting ? active_soldier_->sprint_speed : active_soldier_->walk_speed;
        const float depth_ratio = registry_.gameplay_config().depth_speed_ratio;
        move_actor_with_collisions(player_, move_x * speed * clamped_dt, move_y * speed * depth_ratio * clamped_dt);
    }

    if (player_.action_lock_timer <= 0.0f) {
        if (moving) {
            player_.anim.play(sprinting ? "Run" : "Walk", true);
        } else {
            player_.anim.play("Idle", true);
        }
    }

    if (active_soldier_) {
        if (const auto* set = get_anim_set(active_soldier_->sprite_dir)) {
            player_.anim.update(clamped_dt, *set);
        }
    }

    // Update demo infected showcase (patrolling + periodic Jumper 3D leap!)
    for (auto& enemy : enemies_) {
        enemy.hit_flash = std::max(0.0f, enemy.hit_flash - clamped_dt * 4.5f);
        enemy.action_lock_timer = std::max(0.0f, enemy.action_lock_timer - clamped_dt);

        // Apply knockback & vertical Z gravity
        if (std::abs(enemy.vel.x) > 1.0f) {
            move_actor_with_collisions(enemy, enemy.vel.x * clamped_dt, 0.0f);
            enemy.vel.x *= std::exp(-8.0f * clamped_dt);
        }
        if (enemy.pos.z > 0.0f || enemy.vel.z > 0.0f) {
            enemy.pos.z += enemy.vel.z * clamped_dt;
            enemy.vel.z -= kGravityZ * clamped_dt;
            if (enemy.pos.z <= 0.0f) {
                enemy.pos.z = 0.0f;
                enemy.vel.z = 0.0f;
            }
        }

        const auto* def = registry_.find_enemy(enemy.def_id);
        if (enemy.alive && def && enemy.action_lock_timer <= 0.0f) {
            enemy.ai_timer -= clamped_dt;
            if (def->behavior_profile == "leap_pinner") {
                if (enemy.pos.z <= 0.0f && enemy.ai_timer <= 0.0f) {
                    enemy.vel.z = 420.0f;
                    enemy.vel.x = (enemy.facing_right ? 1.0f : -1.0f) * 260.0f;
                    enemy.facing_right = !enemy.facing_right;
                    enemy.ai_timer = 3.2f;
                    enemy.anim.play("Jump", false, 10.0f, true);
                } else if (enemy.pos.z <= 0.0f) {
                    enemy.anim.play("Idle", true);
                }
            } else {
                // Gentle patrol along X to keep the street alive
                const float offset = enemy.pos.x - enemy.patrol_origin_x;
                if (offset > 120.0f) enemy.facing_right = false;
                if (offset < -120.0f) enemy.facing_right = true;
                const float patrol_speed = def->walk_speed * 0.55f;
                move_actor_with_collisions(enemy, (enemy.facing_right ? 1.0f : -1.0f) * patrol_speed * clamped_dt, 0.0f);
                enemy.anim.play("Walk", true);
            }
        }

        if (def) {
            if (const auto* set = get_anim_set(def->sprite_dir)) {
                enemy.anim.update(clamped_dt, *set);
            }
        }
    }

    // Update 3D arcing grenades & airstrike bombs
    for (auto it = projectiles_.begin(); it != projectiles_.end();) {
        it->pos += it->vel * clamped_dt;
        it->vel.z -= kGravityZ * clamped_dt;
        if (it->pos.z <= 0.0f) {
            it->pos.z = 0.0f;
            detonate_projectile(*it);
            it = projectiles_.erase(it);
        } else {
            ++it;
        }
    }

    // Decay VFX glows & tracers
    for (auto it = glows_.begin(); it != glows_.end();) {
        it->remaining -= clamped_dt;
        if (it->remaining <= 0.0f) {
            it = glows_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = tracers_.begin(); it != tracers_.end();) {
        it->remaining -= clamped_dt;
        if (it->remaining <= 0.0f) {
            it = tracers_.erase(it);
        } else {
            ++it;
        }
    }

    camera_.follow(player_.pos.x, player_.pos.y, clamped_dt);
    camera_.update_shake(clamped_dt);
}

void SandboxScene::render() {
    renderer_.begin_frame(camera_);

    // Submit obstacles
    for (const auto& obs : obstacles_) {
        if (obs.texture) {
            renderer_.submit_obstacle({obs.texture, Vec3{obs.def.x, obs.def.y, 0.0f},
                                       obs.def.half_w, obs.def.half_d, obs.flat_on_ground});
        }
        renderer_.submit_debug_box({FootprintBox{Vec3{obs.def.x, obs.def.y, 0.0f}, obs.def.half_w, obs.def.half_d,
                                                 obs.flat_on_ground ? 12.0f : 72.0f},
                                    SDL_Color{255, 175, 50, 200}});
    }

    // Submit player
    if (active_soldier_) {
        if (const auto* set = get_anim_set(active_soldier_->sprite_dir)) {
            if (const auto* clip = set->find_or_fallback(player_.anim.current_clip())) {
                renderer_.submit_sprite({clip, player_.anim.current_frame(), player_.pos, player_.base_scale,
                                         player_.half_d, player_.facing_right, true, 32.0f, 10.0f, player_.hit_flash});
            }
        }
    }
    renderer_.submit_debug_box({player_.footprint(), SDL_Color{75, 255, 130, 220}});

    // Submit infected
    for (const auto& enemy : enemies_) {
        const auto* def = registry_.find_enemy(enemy.def_id);
        if (!def) {
            continue;
        }
        if (const auto* set = get_anim_set(def->sprite_dir)) {
            if (const auto* clip = set->find_or_fallback(enemy.anim.current_clip())) {
                renderer_.submit_sprite({clip, enemy.anim.current_frame(), enemy.pos, enemy.base_scale,
                                         enemy.half_d, enemy.facing_right, enemy.alive, 30.0f, 9.5f, enemy.hit_flash});
            }
        }
        if (enemy.alive) {
            renderer_.submit_debug_box({enemy.footprint(), SDL_Color{255, 85, 95, 200}});
        }
    }

    // Submit 3D projectiles
    for (const auto& proj : projectiles_) {
        const ProjectileVisualKind vk =
            proj.is_airstrike ? ProjectileVisualKind::AirstrikeBomb : ProjectileVisualKind::FragGrenade;
        renderer_.submit_projectile({proj.pos, proj.is_airstrike ? 10.0f : 7.0f,
                                     proj.is_airstrike ? SDL_Color{255, 110, 50, 255} : SDL_Color{150, 220, 90, 255},
                                     true, vk, proj.vel.x >= 0.0f, 0.0f});
    }

    // Submit glows & tracers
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

void SandboxScene::render_imgui() {
    // Minimal throw-charge indicator when holding G
    if (charging_throw_) {
        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(ImVec2(center.x - 110.0f, center.y + 180.0f), ImGuiCond_Always);
        ImGui::Begin("##ThrowCharge", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::TextUnformatted("Grenade Throw Charge");
        ImGui::ProgressBar(throw_charge_sec_ / kMaxThrowChargeSec, ImVec2(200.0f, 16.0f));
        ImGui::End();
    }

    if (!show_inspector_) {
        return;
    }

    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360.0f, 470.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.84f);
    ImGui::Begin("Undying — 2.5D Sandbox (F1 to hide)");

    if (active_soldier_ && active_weapon_) {
        ImGui::Text("Soldier: %s | Weapon: %s", active_soldier_->display_name.c_str(),
                    active_weapon_->display_name.c_str());
        ImGui::Text("Ammo: %d / %d  |  State: %s  |  Pos: (%.0f, %.0f, %.0f)", mag_ammo_, reserve_ammo_,
                    player_.anim.current_clip().c_str(), player_.pos.x, player_.pos.y, player_.pos.z);
    }

    ImGui::SeparatorText("Class & Map");
    if (ImGui::BeginCombo("Soldier Class", active_soldier_ ? active_soldier_->display_name.c_str() : "None")) {
        for (std::size_t i = 0; i < registry_.soldiers().size(); ++i) {
            const bool selected = (i == active_soldier_index_);
            if (ImGui::Selectable(registry_.soldiers()[i].display_name.c_str(), selected)) {
                select_soldier(i);
            }
        }
        ImGui::EndCombo();
    }

    if (ImGui::BeginCombo("Map", active_map_ ? active_map_->display_name.c_str() : "None")) {
        for (std::size_t i = 0; i < registry_.maps().size(); ++i) {
            const bool selected = (i == active_map_index_);
            if (ImGui::Selectable(registry_.maps()[i].display_name.c_str(), selected)) {
                load_map(i);
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SeparatorText("2.5D Depth Controls");
    float pale_blend = renderer_.mood_pale_blend();
    if (ImGui::SliderFloat("Bright <-> Pale Mood", &pale_blend, 0.0f, 1.0f)) {
        renderer_.set_mood_pale_blend(pale_blend);
    }
    bool depth_scale = renderer_.depth_scaling_enabled();
    if (ImGui::Checkbox("Depth Perspective Scaling", &depth_scale)) {
        renderer_.set_depth_scaling_enabled(depth_scale);
    }
    bool fg_occ = renderer_.foreground_occluders_enabled();
    if (ImGui::Checkbox("Foreground Parallax Occluders", &fg_occ)) {
        renderer_.set_foreground_occluders_enabled(fg_occ);
    }
    ImGui::Checkbox("Vertical Camera Follow", &camera_.vertical_follow_enabled);
    bool debug_boxes = renderer_.debug_overlay();
    if (ImGui::Checkbox("Debug Footprints & Road Band (F2)", &debug_boxes)) {
        renderer_.set_debug_overlay(debug_boxes);
    }

    if (ImGui::Button("Respawn Infected")) {
        spawn_demo_infected();
    }
    ImGui::SameLine();
    if (ImGui::Button("Test Screen Shake")) {
        camera_.add_trauma(0.65f);
    }

    ImGui::SeparatorText("Audio");
    bool muted = audio_.muted();
    if (ImGui::Checkbox("Mute Audio", &muted)) {
        audio_.set_muted(muted);
    }
    float music_vol = audio_.music_volume();
    if (ImGui::SliderFloat("Music Volume", &music_vol, 0.0f, 1.0f)) {
        audio_.set_music_volume(music_vol);
    }

    ImGui::SeparatorText("Controls");
    ImGui::BulletText("WASD / Arrows: Move (Shift: Sprint)");
    ImGui::BulletText("J / Space: Shoot | R: Reload");
    ImGui::BulletText("K / F: Melee Shove (knockback + Z pop)");
    ImGui::BulletText("G (hold): Charge Grenade / P90 Airstrike");
    ImGui::BulletText("1 / 2 / 3: Switch Soldier | F1: Hide UI | F2: Hitboxes");

    ImGui::End();
}

} // namespace undying::client
