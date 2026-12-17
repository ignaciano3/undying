#pragma once

#include "audio/AudioManager.hpp"
#include "content/ContentRegistry.hpp"
#include "math/Vec3.hpp"
#include "render/Renderer25D.hpp"
#include "render/SpriteSheet.hpp"
#include "render/TextureCache.hpp"

#include <SDL3/SDL.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace undying::client {

/// Milestone 1 playable local sandbox verifying the 2.5D depth renderer,
/// sprite animation state machines, obstacle collisions, shooting alignment,
/// melee shove, parabolic grenades, and P90 airstrikes.
class SandboxScene {
public:
    SandboxScene(const ContentRegistry& registry, TextureCache& textures, Renderer25D& renderer, AudioManager& audio);

    void initialize();
    void handle_event(const SDL_Event& event);
    void update(float dt);
    void render();
    void render_imgui();

private:
    struct SandboxObstacle {
        ObstaclePlacement def{};
        const TextureEntry* texture = nullptr;
        bool flat_on_ground = true;
    };

    struct SandboxActor {
        std::string def_id;
        bool is_player = false;
        Vec3 pos{};
        Vec3 vel{};
        float half_w = 20.0f;
        float half_d = 12.0f;
        float height = 96.0f;
        float base_scale = 2.0f;
        bool facing_right = true;
        float health = 100.0f;
        float max_health = 100.0f;
        float hit_flash = 0.0f;
        float action_lock_timer = 0.0f;
        float ai_timer = 0.0f;
        float patrol_origin_x = 0.0f;
        bool alive = true;
        AnimationPlayer anim;

        FootprintBox footprint() const noexcept {
            return FootprintBox{pos, half_w, half_d, height};
        }
    };

    struct ArcProjectile {
        Vec3 pos{};
        Vec3 vel{};
        bool is_airstrike = false;
        float blast_rx = 220.0f;
        float blast_ry = 95.0f;
        float damage = 65.0f;
    };

    struct TimedVfx {
        Vec3 pos{};
        float radius = 64.0f;
        SDL_Color color{255, 200, 90, 220};
        float remaining = 0.1f;
        float duration = 0.1f;
    };

    struct TimedTracer {
        Vec3 start{};
        Vec3 end{};
        SDL_Color color{255, 235, 160, 220};
        float remaining = 0.08f;
    };

    void load_map(std::size_t map_index);
    void select_soldier(std::size_t soldier_index);
    void spawn_demo_infected();
    bool collides_any_obstacle(const FootprintBox& box) const noexcept;
    Vec3 find_clear_spawn(Vec3 desired, float half_w, float half_d, float height) const noexcept;
    void move_actor_with_collisions(SandboxActor& actor, float dx, float dy);

    void trigger_shoot();
    void trigger_reload();
    void trigger_shove();
    void trigger_grenade_or_airstrike(float charge_ratio);
    void detonate_projectile(const ArcProjectile& proj);

    const SpriteAnimationSet* get_anim_set(const std::string& sprite_dir);

    const ContentRegistry& registry_;
    TextureCache& textures_;
    Renderer25D& renderer_;
    AudioManager& audio_;

    std::size_t active_map_index_ = 0;
    std::size_t active_soldier_index_ = 0;
    const MapDef* active_map_ = nullptr;
    const SoldierDef* active_soldier_ = nullptr;
    const WeaponDef* active_weapon_ = nullptr;

    Camera25D camera_{};
    SandboxActor player_{};
    std::vector<SandboxActor> enemies_;
    std::vector<SandboxObstacle> obstacles_;
    std::vector<ArcProjectile> projectiles_;
    std::vector<TimedVfx> glows_;
    std::vector<TimedTracer> tracers_;
    std::unordered_map<std::string, SpriteAnimationSet> anim_sets_;

    // Player combat state
    int mag_ammo_ = 50;
    int reserve_ammo_ = 250;
    float fire_cooldown_ = 0.0f;
    float shove_cooldown_ = 0.0f;
    float skill_cooldown_ = 0.0f;
    bool charging_throw_ = false;
    float throw_charge_sec_ = 0.0f;
    bool show_inspector_ = true;
};

} // namespace undying::client
