#pragma once

#include "content/ContentTypes.hpp"
#include "math/Projection25D.hpp"
#include "math/Vec3.hpp"
#include "render/Camera25D.hpp"
#include "render/SpriteSheet.hpp"
#include "render/TextureCache.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace undying::client {

struct SpriteDrawCmd {
    const SpriteClip* clip = nullptr;
    int frame_index = 0;
    Vec3 world_pos{};
    float base_scale = 2.0f;
    float footprint_half_d = 12.0f;
    bool facing_right = true;
    bool cast_shadow = true;
    float shadow_radius_x = 34.0f;
    float shadow_radius_y = 11.0f;
    float hit_flash = 0.0f; // 0..1 white/red flash
    SDL_Color tint{255, 255, 255, 255};
};

struct ObstacleDrawCmd {
    const TextureEntry* texture = nullptr;
    Vec3 world_pos{};
    float half_w = 60.0f;
    float half_d = 22.0f;
    bool flat_on_ground = true; // True for craters/cracks (drawn under shadows & actors)
};

struct GlowDrawCmd {
    Vec3 world_pos{};
    float radius = 48.0f;
    SDL_Color color{255, 200, 90, 220};
};

enum class ProjectileVisualKind : std::uint8_t {
    FragGrenade = 0,
    SmokeGrenade = 1,
    AirstrikeBomb = 2,
    VenomBall = 3,
};

inline ProjectileVisualKind projectile_visual_kind_from_id(std::string_view id) noexcept {
    if (id == "smoke_grenade") return ProjectileVisualKind::SmokeGrenade;
    if (id == "airstrike_bomb") return ProjectileVisualKind::AirstrikeBomb;
    if (id == "venom_ball") return ProjectileVisualKind::VenomBall;
    return ProjectileVisualKind::FragGrenade;
}

struct ProjectileDrawCmd {
    Vec3 world_pos{};
    float radius = 8.0f;
    SDL_Color color{230, 180, 60, 255};
    bool cast_shadow = true;
    ProjectileVisualKind kind = ProjectileVisualKind::FragGrenade;
    bool facing_right = true;
    float rotation_deg = 0.0f;
};

struct TracerDrawCmd {
    Vec3 start{};
    Vec3 end{};
    SDL_Color color{255, 235, 160, 210};
    float thickness = 3.0f;
};

struct HazardDrawCmd {
    Vec3 world_pos{};
    float radius_x = 120.0f;
    float radius_y = 50.0f;
    bool is_smoke = false; // false = glowing acid puddle on ground, true = billowing smoke cloud
    float fade = 1.0f;
};

enum class PickupVisualKind : std::uint8_t {
    Ammo = 0,
    Medkit = 1,
    Pills = 2,
    Grenade = 3,
};

struct PickupDrawCmd {
    Vec3 world_pos{};
    PickupVisualKind kind = PickupVisualKind::Ammo;
};

struct BeaconDrawCmd {
    float world_x = 0.0f;
    float road_y = 980.0f;
    bool active = false;
};

struct DebugBoxCmd {
    FootprintBox box{};
    SDL_Color color{80, 255, 120, 200};
};

struct HealthBarDrawCmd {
    Vec3 world_pos{};
    float height = 96.0f;
    float fraction = 1.0f;
    float temp_fraction = 0.0f;
    bool downed = false;
    float revive_fraction = 0.0f;
};

struct AmbientParticle {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float size = 3.0f;
    float parallax = 1.0f;
    float alpha = 0.5f;
    bool foreground = false;
    bool ember = false;
};

/// 2.5D hardware-accelerated SDL3 renderer:
/// - Multi-layer tiled parallax with Bright <-> Pale cross-fade
/// - Ground-anchor Y-sorting (Painter's algorithm)
/// - Dynamic elliptical ground contact shadows responding to Z height
/// - Depth-band perspective scaling
/// - Foreground silhouette occluder layer + multi-depth ash/ember particles
/// - Additive glows, tracers, and optional debug footprint overlay
class Renderer25D {
public:
    Renderer25D(SDL_Renderer* renderer, TextureCache& cache);

    void set_map(const MapDef& map, const GameplayConfig& gameplay);
    void set_mood_pale_blend(float blend) noexcept;
    void set_foreground_occluders_enabled(bool enabled) noexcept { foreground_enabled_ = enabled; }
    void set_depth_scaling_enabled(bool enabled) noexcept { depth_scaling_enabled_ = enabled; }
    void set_debug_overlay(bool enabled) noexcept { debug_overlay_ = enabled; }

    float mood_pale_blend() const noexcept { return mood_pale_blend_; }
    bool foreground_occluders_enabled() const noexcept { return foreground_enabled_; }
    bool depth_scaling_enabled() const noexcept { return depth_scaling_enabled_; }
    bool debug_overlay() const noexcept { return debug_overlay_; }
    const DepthBand& depth_band() const noexcept { return depth_band_; }

    void update_ambient(float dt);

    void begin_frame(const Camera25D& camera);
    void submit_obstacle(const ObstacleDrawCmd& cmd);
    void submit_sprite(const SpriteDrawCmd& cmd);
    void submit_projectile(const ProjectileDrawCmd& cmd);
    void submit_glow(const GlowDrawCmd& cmd);
    void submit_tracer(const TracerDrawCmd& cmd);
    void submit_hazard(const HazardDrawCmd& cmd);
    void submit_pickup(const PickupDrawCmd& cmd);
    void submit_beacon(const BeaconDrawCmd& cmd);
    void submit_debug_box(const DebugBoxCmd& cmd);
    void submit_health_bar(const HealthBarDrawCmd& cmd);
    void end_frame();

private:
    struct ResolvedLayer {
        const TextureEntry* bright = nullptr;
        const TextureEntry* pale = nullptr;
        float scroll_factor = 1.0f;
        bool foreground = false;
        bool is_road = false;
    };

    struct ViewportTransform {
        float offset_x = 0.0f;
        float offset_y = 0.0f;
        float scale = 1.0f;
        float width = kVirtualWidth;
        float height = kVirtualHeight;
    };

    ViewportTransform compute_viewport() const;
    SDL_FRect virtual_to_window(float vx, float vy, float vw, float vh, const ViewportTransform& vp) const noexcept;
    float effective_scale(float world_y) const noexcept;

    void draw_tiled_layer(const TextureEntry* tex, float scroll_factor, float alpha, SDL_Color mod,
                          float y_offset_virtual, float height_scale, const ViewportTransform& vp) const;
    void draw_tiled_layer_band(const TextureEntry* tex, float scroll_factor, float x_phase_virtual,
                               float src_y_norm, float src_h_norm, float dst_y_virtual, float dst_h_virtual,
                               float alpha, SDL_Color mod, const ViewportTransform& vp) const;
    void draw_tiled_road(const TextureEntry* tex, float scroll_factor, float alpha, float horizon_shift,
                         const ViewportTransform& vp) const;
    void draw_background_parallax(const ViewportTransform& vp) const;
    void draw_road_depth_vignette(const ViewportTransform& vp) const;
    void draw_ground_obstacles(const ViewportTransform& vp);
    void draw_acid_puddles(const ViewportTransform& vp) const;
    void draw_beacons(const ViewportTransform& vp) const;
    void draw_ground_shadow(const Vec3& pos, float rx, float ry, const ViewportTransform& vp) const;
    void draw_shadows(const ViewportTransform& vp) const;
    void draw_pickup_item(const PickupDrawCmd& pk, const ViewportTransform& vp) const;
    void draw_sprite_item(const SpriteDrawCmd& sp, const ViewportTransform& vp) const;
    void draw_projectile_item(const ProjectileDrawCmd& proj, const ViewportTransform& vp) const;
    void draw_sorted_world_objects(const ViewportTransform& vp) const;
    void draw_tracers_and_glows(const ViewportTransform& vp) const;
    void draw_smoke_clouds(const ViewportTransform& vp) const;
    void draw_particles(bool foreground, const ViewportTransform& vp) const;
    void draw_foreground_occluders(const ViewportTransform& vp) const;
    void draw_debug(const ViewportTransform& vp) const;
    void draw_health_bars(const ViewportTransform& vp) const;

    SDL_Renderer* renderer_ = nullptr;
    TextureCache& cache_;

    DepthBand depth_band_{};
    Camera25D frame_camera_{};
    std::vector<ResolvedLayer> layers_;
    const TextureEntry* foreground_silhouette_tex_ = nullptr;
    std::array<const TextureEntry*, 4> pickup_textures_{};
    std::array<const TextureEntry*, 4> projectile_textures_{};
    const TextureEntry* acid_puddle_tex_ = nullptr;
    const TextureEntry* smoke_puff_tex_ = nullptr;
    const TextureEntry* beacon_idle_tex_ = nullptr;
    const TextureEntry* beacon_active_tex_ = nullptr;

    float mood_pale_blend_ = 0.0f;
    bool foreground_enabled_ = true;
    bool depth_scaling_enabled_ = true;
    bool debug_overlay_ = false;

    std::vector<ObstacleDrawCmd> ground_obstacles_;
    std::vector<ObstacleDrawCmd> vertical_obstacles_;
    std::vector<SpriteDrawCmd> sprites_;
    std::vector<ProjectileDrawCmd> projectiles_;
    std::vector<GlowDrawCmd> glows_;
    std::vector<TracerDrawCmd> tracers_;
    std::vector<HazardDrawCmd> hazards_;
    std::vector<PickupDrawCmd> pickups_;
    std::vector<BeaconDrawCmd> beacons_;
    std::vector<DebugBoxCmd> debug_boxes_;
    std::vector<HealthBarDrawCmd> health_bars_;
    std::vector<AmbientParticle> particles_;
};

} // namespace undying::client
