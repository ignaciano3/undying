#include "render/Renderer25D.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace undying::client {

namespace {

float hash_unit(std::uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return static_cast<float>(x & 0x00FFFFFFU) / static_cast<float>(0x01000000U);
}

} // namespace

float Camera25D::desired_y_for(float target_y) const noexcept {
    if (!vertical_follow_enabled || road_y_max <= road_y_min) {
        return 0.0f;
    }
    const float t = std::clamp((target_y - road_y_min) / (road_y_max - road_y_min), 0.0f, 1.0f);
    const float min_cam_y = std::clamp(road_y_min - 840.0f, -110.0f, 0.0f);
    const float max_cam_y = std::max(48.0f, road_y_max - 1012.0f);
    return min_cam_y + (max_cam_y - min_cam_y) * t;
}

void Camera25D::follow(float target_x, float dt) {
    float desired_x = target_x - kVirtualWidth * 0.5f;
    if (!circular_wrap) {
        const float max_cam_x = std::max(0.0f, map_width - kVirtualWidth);
        desired_x = std::clamp(desired_x, 0.0f, max_cam_x);
    }
    const float t = 1.0f - std::exp(-7.5f * std::max(0.0f, dt));
    x += (desired_x - x) * t;
    if (!circular_wrap) {
        const float max_cam_x = std::max(0.0f, map_width - kVirtualWidth);
        x = std::clamp(x, 0.0f, max_cam_x);
    }
}

void Camera25D::follow(float target_x, float target_y, float dt) {
    follow(target_x, dt);
    const float desired_y = desired_y_for(target_y);
    const float ty = 1.0f - std::exp(-6.0f * std::max(0.0f, dt));
    y += (desired_y - y) * ty;
}

void Camera25D::add_trauma(float amount) {
    trauma = std::clamp(trauma + amount, 0.0f, 1.0f);
}

void Camera25D::update_shake(float dt) {
    shake_time += dt;
    trauma = std::max(0.0f, trauma - dt * 2.1f);
    const float shake = trauma * trauma;
    shake_offset_x = std::sin(shake_time * 53.0f) * 26.0f * shake;
    shake_offset_y = std::cos(shake_time * 47.0f) * 18.0f * shake;
}

Renderer25D::Renderer25D(SDL_Renderer* renderer, TextureCache& cache)
    : renderer_(renderer), cache_(cache) {
    // Seed atmospheric dust (background) and drifting embers (foreground)
    particles_.reserve(64);
    for (std::uint32_t i = 0; i < 64; ++i) {
        AmbientParticle p;
        p.x = hash_unit(i * 17 + 1) * kVirtualWidth;
        p.y = hash_unit(i * 31 + 3) * kVirtualHeight;
        p.foreground = (i >= 44);
        p.ember = (i % 5 == 0);
        p.parallax = p.foreground ? 1.32f : (0.35f + hash_unit(i * 13 + 7) * 0.45f);
        p.vx = -(18.0f + hash_unit(i * 23 + 11) * 42.0f) * (p.foreground ? 1.5f : 1.0f);
        p.vy = p.ember ? -(12.0f + hash_unit(i * 41 + 5) * 24.0f) : (8.0f + hash_unit(i * 19 + 2) * 14.0f);
        p.size = p.foreground ? (4.0f + hash_unit(i * 29 + 9) * 5.0f) : (2.0f + hash_unit(i * 37 + 4) * 3.0f);
        p.alpha = p.foreground ? 0.55f : 0.32f;
        particles_.push_back(p);
    }

    // Load pickup sprites (fallback to procedural shapes if any file is missing)
    pickup_textures_[static_cast<std::size_t>(PickupVisualKind::Ammo)] =
        cache_.load_trimmed("media/pickups/ammo_crate.png", SDL_SCALEMODE_NEAREST);
    pickup_textures_[static_cast<std::size_t>(PickupVisualKind::Medkit)] =
        cache_.load_trimmed("media/pickups/medkit.png", SDL_SCALEMODE_NEAREST);
    pickup_textures_[static_cast<std::size_t>(PickupVisualKind::Pills)] =
        cache_.load_trimmed("media/pickups/pain_pills.png", SDL_SCALEMODE_NEAREST);
    pickup_textures_[static_cast<std::size_t>(PickupVisualKind::Grenade)] =
        cache_.load_trimmed("media/pickups/grenade_pack.png", SDL_SCALEMODE_NEAREST);

    // Load projectile sprites (fallback to solid squares if any file is missing)
    projectile_textures_[static_cast<std::size_t>(ProjectileVisualKind::FragGrenade)] =
        cache_.load_trimmed("media/projectiles/frag_grenade.png", SDL_SCALEMODE_NEAREST);
    projectile_textures_[static_cast<std::size_t>(ProjectileVisualKind::SmokeGrenade)] =
        cache_.load_trimmed("media/projectiles/smoke_grenade.png", SDL_SCALEMODE_NEAREST);
    projectile_textures_[static_cast<std::size_t>(ProjectileVisualKind::AirstrikeBomb)] =
        cache_.load_trimmed("media/projectiles/airstrike_bomb.png", SDL_SCALEMODE_NEAREST);
    projectile_textures_[static_cast<std::size_t>(ProjectileVisualKind::VenomBall)] =
        cache_.load_trimmed("media/projectiles/venom_ball.png", SDL_SCALEMODE_NEAREST);

    // Load hazard & campaign prop sprites (fallback to procedural shapes if any file is missing)
    acid_puddle_tex_ = cache_.load_trimmed("media/hazards/acid_puddle.png", SDL_SCALEMODE_NEAREST);
    smoke_puff_tex_ = cache_.load_trimmed("media/hazards/smoke_puff.png", SDL_SCALEMODE_NEAREST);
    beacon_idle_tex_ = cache_.load_trimmed("media/props/extraction_beacon_idle.png", SDL_SCALEMODE_NEAREST);
    beacon_active_tex_ = cache_.load_trimmed("media/props/extraction_beacon_active.png", SDL_SCALEMODE_NEAREST);
}

void Renderer25D::set_map(const MapDef& map, const GameplayConfig& gameplay) {
    depth_band_.road_y_min = map.road_y_min;
    depth_band_.road_y_max = map.road_y_max;
    depth_band_.min_scale = gameplay.min_depth_scale;
    depth_band_.max_scale = gameplay.max_depth_scale;

    layers_.clear();
    foreground_silhouette_tex_ = nullptr;

    for (const auto& layer : map.layers) {
        ResolvedLayer rl;
        rl.scroll_factor = layer.scroll_factor;
        rl.foreground = layer.is_foreground;
        rl.is_road = !layer.is_foreground && layer.scroll_factor >= 0.99f;
        if (!layer.texture_bright.empty()) {
            rl.bright = cache_.load(layer.texture_bright, SDL_SCALEMODE_NEAREST);
        }
        if (!layer.texture_pale.empty()) {
            rl.pale = cache_.load(layer.texture_pale, SDL_SCALEMODE_NEAREST);
        }
        layers_.push_back(rl);
    }

    // Use the theme's fence/ruins layer as a subtle darkened foreground parallax occluder
    if (!map.theme_dir.empty()) {
        const std::filesystem::path fence_path = std::filesystem::path(map.theme_dir) / "Bright" / "fence.png";
        if (std::filesystem::exists(cache_.base_path() / fence_path)) {
            foreground_silhouette_tex_ = cache_.load(fence_path, SDL_SCALEMODE_NEAREST);
        }
    }
}

void Renderer25D::set_mood_pale_blend(float blend) noexcept {
    mood_pale_blend_ = std::clamp(blend, 0.0f, 1.0f);
}

void Renderer25D::update_ambient(float dt) {
    for (auto& p : particles_) {
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        if (p.x < -30.0f) p.x += kVirtualWidth + 60.0f;
        if (p.x > kVirtualWidth + 30.0f) p.x -= kVirtualWidth + 60.0f;
        if (p.y < -30.0f) p.y += kVirtualHeight + 60.0f;
        if (p.y > kVirtualHeight + 30.0f) p.y -= kVirtualHeight + 60.0f;
    }
}

void Renderer25D::begin_frame(const Camera25D& camera) {
    frame_camera_ = camera;
    ground_obstacles_.clear();
    vertical_obstacles_.clear();
    sprites_.clear();
    projectiles_.clear();
    glows_.clear();
    tracers_.clear();
    hazards_.clear();
    pickups_.clear();
    beacons_.clear();
    debug_boxes_.clear();
    health_bars_.clear();
}

void Renderer25D::submit_obstacle(const ObstacleDrawCmd& cmd) {
    if (!cmd.texture || !cmd.texture->texture) {
        return;
    }
    if (cmd.flat_on_ground) {
        ground_obstacles_.push_back(cmd);
    } else {
        vertical_obstacles_.push_back(cmd);
    }
}

void Renderer25D::submit_sprite(const SpriteDrawCmd& cmd) {
    if (!cmd.clip || !cmd.clip->texture || !cmd.clip->texture->texture) {
        return;
    }
    sprites_.push_back(cmd);
}

void Renderer25D::submit_projectile(const ProjectileDrawCmd& cmd) {
    projectiles_.push_back(cmd);
}

void Renderer25D::submit_glow(const GlowDrawCmd& cmd) {
    glows_.push_back(cmd);
}

void Renderer25D::submit_tracer(const TracerDrawCmd& cmd) {
    tracers_.push_back(cmd);
}

void Renderer25D::submit_hazard(const HazardDrawCmd& cmd) {
    hazards_.push_back(cmd);
}

void Renderer25D::submit_pickup(const PickupDrawCmd& cmd) {
    pickups_.push_back(cmd);
}

void Renderer25D::submit_beacon(const BeaconDrawCmd& cmd) {
    beacons_.push_back(cmd);
}

void Renderer25D::submit_debug_box(const DebugBoxCmd& cmd) {
    debug_boxes_.push_back(cmd);
}

void Renderer25D::submit_health_bar(const HealthBarDrawCmd& cmd) {
    health_bars_.push_back(cmd);
}

Renderer25D::ViewportTransform Renderer25D::compute_viewport() const {
    int win_w = 1280;
    int win_h = 720;
    SDL_GetCurrentRenderOutputSize(renderer_, &win_w, &win_h);
    const float fw = static_cast<float>(std::max(1, win_w));
    const float fh = static_cast<float>(std::max(1, win_h));

    // Cover or aspect-fit 16:9 cleanly into the window (letterbox-safe)
    const float scale = std::min(fw / kVirtualWidth, fh / kVirtualHeight);
    ViewportTransform vp;
    vp.scale = scale;
    vp.width = kVirtualWidth * scale;
    vp.height = kVirtualHeight * scale;
    vp.offset_x = (fw - vp.width) * 0.5f;
    vp.offset_y = (fh - vp.height) * 0.5f;
    return vp;
}

SDL_FRect Renderer25D::virtual_to_window(float vx, float vy, float vw, float vh,
                                         const ViewportTransform& vp) const noexcept {
    return SDL_FRect{
        vp.offset_x + (vx + frame_camera_.shake_offset_x) * vp.scale,
        vp.offset_y + (vy + frame_camera_.shake_offset_y) * vp.scale,
        vw * vp.scale,
        vh * vp.scale
    };
}

float Renderer25D::effective_scale(float world_y) const noexcept {
    return depth_scaling_enabled_ ? depth_band_.depth_scale(world_y) : 1.0f;
}

void Renderer25D::draw_tiled_layer(const TextureEntry* tex, float scroll_factor, float alpha, SDL_Color mod,
                                   float y_offset_virtual, float height_scale, const ViewportTransform& vp) const {
    if (!tex || !tex->texture || alpha <= 0.001f) {
        return;
    }

    SDL_SetTextureColorMod(tex->texture, mod.r, mod.g, mod.b);
    SDL_SetTextureAlphaMod(tex->texture, static_cast<std::uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));

    const float tile_w = kVirtualWidth;
    const float tile_h = kVirtualHeight * height_scale;
    float scroll = std::fmod(frame_camera_.x * scroll_factor, tile_w);
    if (scroll < 0.0f) {
        scroll += tile_w;
    }

    for (int i = -1; i <= 1; ++i) {
        const float vx = static_cast<float>(i) * tile_w - scroll;
        if (vx + tile_w < -64.0f || vx > kVirtualWidth + 64.0f) {
            continue;
        }
        const SDL_FRect dst = virtual_to_window(vx, y_offset_virtual, tile_w, tile_h, vp);
        SDL_RenderTexture(renderer_, tex->texture, nullptr, &dst);
    }

    SDL_SetTextureColorMod(tex->texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(tex->texture, 255);
}

void Renderer25D::draw_tiled_layer_band(const TextureEntry* tex, float scroll_factor, float x_phase_virtual,
                                        float src_y_norm, float src_h_norm, float dst_y_virtual, float dst_h_virtual,
                                        float alpha, SDL_Color mod, const ViewportTransform& vp) const {
    if (!tex || !tex->texture || tex->width <= 0 || tex->height <= 0 || alpha <= 0.001f || dst_h_virtual <= 0.0f) {
        return;
    }

    SDL_SetTextureColorMod(tex->texture, mod.r, mod.g, mod.b);
    SDL_SetTextureAlphaMod(tex->texture, static_cast<std::uint8_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));

    const float tile_w = kVirtualWidth;
    float scroll = std::fmod(frame_camera_.x * scroll_factor + x_phase_virtual, tile_w);
    if (scroll < 0.0f) {
        scroll += tile_w;
    }

    const SDL_FRect src{
        0.0f,
        src_y_norm * static_cast<float>(tex->height),
        static_cast<float>(tex->width),
        src_h_norm * static_cast<float>(tex->height)
    };

    for (int i = -1; i <= 1; ++i) {
        const float vx = static_cast<float>(i) * tile_w - scroll;
        if (vx + tile_w < -64.0f || vx > kVirtualWidth + 64.0f) {
            continue;
        }
        const SDL_FRect dst = virtual_to_window(vx, dst_y_virtual, tile_w, dst_h_virtual, vp);
        SDL_RenderTexture(renderer_, tex->texture, &src, &dst);
    }

    SDL_SetTextureColorMod(tex->texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(tex->texture, 255);
}

void Renderer25D::draw_tiled_road(const TextureEntry* tex, float scroll_factor, float alpha, float horizon_shift,
                                  const ViewportTransform& vp) const {
    if (!tex || !tex->texture || alpha <= 0.001f) {
        return;
    }

    // Top curb + upper road at exact 1:1 native pixel-art scale
    draw_tiled_layer(tex, scroll_factor, alpha, SDL_Color{255, 255, 255, 255}, horizon_shift, 1.0f, vp);

    if (horizon_shift >= -0.5f) {
        return;
    }

    // Extend the lower ground body at 1:1 native scale using feathered, horizontally phase-shifted strips
    // cropped below the top curb highlight (y = 960..1080 in the 1080p art, aligned to the 4x4 pixel grid).
    constexpr float kBodySrcY = 960.0f;
    constexpr float kBodyH = 120.0f;
    constexpr float kFeatherH = 24.0f;
    constexpr int kFeatherBands = 6;
    constexpr float kBandH = kFeatherH / static_cast<float>(kFeatherBands); // 4.0f
    constexpr std::array<float, 4> kPhaseOffsets{712.0f, 1364.0f, 348.0f, 1020.0f};
    constexpr std::array<float, 4> kShadeMults{0.96f, 0.90f, 0.85f, 0.81f};

    float covered_bottom = kVirtualHeight + horizon_shift;
    for (std::size_t pass = 0; pass < kPhaseOffsets.size() && covered_bottom < kVirtualHeight; ++pass) {
        const float phase = kPhaseOffsets[pass];
        const auto shade = static_cast<std::uint8_t>(std::clamp(kShadeMults[pass] * 255.0f, 0.0f, 255.0f));
        const SDL_Color mod{shade, shade, shade, 255};

        for (int b = 0; b < kFeatherBands; ++b) {
            const float src_y = kBodySrcY + static_cast<float>(b) * kBandH;
            const float dst_y = covered_bottom - kFeatherH + static_cast<float>(b) * kBandH;
            const float feather_alpha =
                alpha * static_cast<float>(b + 1) / static_cast<float>(kFeatherBands + 1);
            draw_tiled_layer_band(tex, scroll_factor, phase, src_y / kVirtualHeight, kBandH / kVirtualHeight,
                                  dst_y, kBandH, feather_alpha, mod, vp);
        }

        const float solid_src_y = kBodySrcY + kFeatherH;
        const float solid_h = kBodyH - kFeatherH; // 96.0f
        draw_tiled_layer_band(tex, scroll_factor, phase, solid_src_y / kVirtualHeight, solid_h / kVirtualHeight,
                              covered_bottom, solid_h, alpha, mod, vp);

        covered_bottom += solid_h;
    }
}

void Renderer25D::draw_background_parallax(const ViewportTransform& vp) const {
    constexpr float kArtRoadCurbY = 916.0f;
    const float horizon_shift = std::min(0.0f, depth_band_.road_y_min - kArtRoadCurbY);

    const SDL_Color white{255, 255, 255, 255};
    for (const auto& layer : layers_) {
        if (layer.foreground) {
            continue;
        }
        if (layer.is_road) {
            const float road_y_shift = horizon_shift - frame_camera_.y;
            if (layer.bright) {
                draw_tiled_road(layer.bright, layer.scroll_factor, 1.0f, road_y_shift, vp);
            }
            if (layer.pale && mood_pale_blend_ > 0.001f) {
                draw_tiled_road(layer.pale, layer.scroll_factor, mood_pale_blend_, road_y_shift, vp);
            }
            continue;
        }

        const float y_parallax = 0.35f + 0.65f * layer.scroll_factor;
        const float y_offset =
            (layer.scroll_factor > 0.05f) ? std::min(0.0f, horizon_shift - frame_camera_.y * y_parallax) : 0.0f;
        if (layer.bright) {
            draw_tiled_layer(layer.bright, layer.scroll_factor, 1.0f, white, y_offset, 1.0f, vp);
        }
        if (layer.pale && mood_pale_blend_ > 0.001f) {
            draw_tiled_layer(layer.pale, layer.scroll_factor, mood_pale_blend_, white, y_offset, 1.0f, vp);
        }
    }
}

void Renderer25D::draw_road_depth_vignette(const ViewportTransform& vp) const {
    // Subtle dark atmospheric grounding along the far curb to separate background ruins from the street
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    for (int band = 0; band < 6; ++band) {
        const float t = static_cast<float>(band) / 6.0f;
        const std::uint8_t a = static_cast<std::uint8_t>((1.0f - t) * 58.0f);
        SDL_SetRenderDrawColor(renderer_, 12, 10, 14, a);
        const SDL_FRect r = virtual_to_window(0.0f, (depth_band_.road_y_min - frame_camera_.y) - 12.0f + band * 12.0f,
                                              kVirtualWidth, 12.0f, vp);
        SDL_RenderFillRect(renderer_, &r);
    }
}

void Renderer25D::draw_ground_shadow(const Vec3& pos, float rx, float ry, const ViewportTransform& vp) const {
    const TextureEntry* shadow = cache_.shadow_texture();
    if (!shadow || !shadow->texture) {
        return;
    }

    const float ds = effective_scale(pos.y);
    const float hs = DepthBand::shadow_height_scale(pos.z);
    const float ha = DepthBand::shadow_height_alpha(pos.z);

    const float w = rx * 2.0f * ds * hs;
    const float h = ry * 2.0f * ds * hs;
    const float vx = (pos.x - frame_camera_.x) - w * 0.5f;
    const float vy = (pos.y - frame_camera_.y) - h * 0.5f;

    SDL_SetTextureAlphaMod(shadow->texture, static_cast<std::uint8_t>(std::clamp(ha, 0.0f, 1.0f) * 235.0f));
    const SDL_FRect dst = virtual_to_window(vx, vy, w, h, vp);
    SDL_RenderTexture(renderer_, shadow->texture, nullptr, &dst);
    SDL_SetTextureAlphaMod(shadow->texture, 255);
}

void Renderer25D::draw_particles(bool foreground, const ViewportTransform& vp) const {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    for (const auto& p : particles_) {
        if (p.foreground != foreground) {
            continue;
        }
        float vx = std::fmod(p.x - frame_camera_.x * p.parallax, kVirtualWidth);
        if (vx < 0.0f) {
            vx += kVirtualWidth;
        }
        float vy = std::fmod(p.y - frame_camera_.y * (p.foreground ? 1.15f : 0.45f), kVirtualHeight);
        if (vy < 0.0f) {
            vy += kVirtualHeight;
        }
        if (p.ember) {
            SDL_SetRenderDrawColor(renderer_, 255, 165, 70, static_cast<std::uint8_t>(p.alpha * 255.0f));
        } else {
            SDL_SetRenderDrawColor(renderer_, 210, 205, 195, static_cast<std::uint8_t>(p.alpha * 180.0f));
        }
        const SDL_FRect dst = virtual_to_window(vx, vy, p.size, p.size, vp);
        SDL_RenderFillRect(renderer_, &dst);
    }
}

void Renderer25D::draw_foreground_occluders(const ViewportTransform& vp) const {
    if (!foreground_enabled_) {
        return;
    }

    // Explicit foreground parallax layers from map YAML
    const SDL_Color fg_tint{28, 24, 30, 255};
    for (const auto& layer : layers_) {
        if (!layer.foreground) {
            continue;
        }
        if (layer.bright) {
            draw_tiled_layer(layer.bright, layer.scroll_factor, 0.85f, fg_tint, -frame_camera_.y * 1.15f, 1.0f, vp);
        }
    }

    // Automatic darkened foreground silhouette strip scrolling faster than camera (1.22x)
    if (foreground_silhouette_tex_) {
        draw_tiled_layer(foreground_silhouette_tex_, 1.22f, 0.36f, SDL_Color{14, 12, 16, 255},
                         245.0f - frame_camera_.y * 0.45f, 1.0f, vp);
    }

    // Subtle bottom foreground vignette edge
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    for (int band = 0; band < 4; ++band) {
        const std::uint8_t a = static_cast<std::uint8_t>((band + 1) * 12);
        SDL_SetRenderDrawColor(renderer_, 8, 8, 12, a);
        const SDL_FRect r = virtual_to_window(0.0f, kVirtualHeight - 24.0f + band * 6.0f,
                                              kVirtualWidth, 6.0f, vp);
        SDL_RenderFillRect(renderer_, &r);
    }
}

void Renderer25D::draw_debug(const ViewportTransform& vp) const {
    if (!debug_overlay_) {
        return;
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

    // Draw walkable road band boundaries
    SDL_SetRenderDrawColor(renderer_, 60, 220, 255, 190);
    const SDL_FRect top_line = virtual_to_window(0.0f, depth_band_.road_y_min - frame_camera_.y, kVirtualWidth, 2.0f, vp);
    const SDL_FRect bot_line = virtual_to_window(0.0f, depth_band_.road_y_max - frame_camera_.y, kVirtualWidth, 2.0f, vp);
    SDL_RenderFillRect(renderer_, &top_line);
    SDL_RenderFillRect(renderer_, &bot_line);

    // Draw entity ground footprints & Z height stems
    for (const auto& dbg : debug_boxes_) {
        const auto& b = dbg.box;
        SDL_SetRenderDrawColor(renderer_, dbg.color.r, dbg.color.g, dbg.color.b, dbg.color.a);
        const SDL_FRect foot = virtual_to_window(
            b.min_x() - frame_camera_.x, b.min_y() - frame_camera_.y, b.half_w * 2.0f, b.half_d * 2.0f, vp);
        SDL_RenderRect(renderer_, &foot);

        if (b.origin.z > 1.0f) {
            SDL_SetRenderDrawColor(renderer_, 255, 220, 80, 220);
            const SDL_FRect stem = virtual_to_window(
                b.origin.x - frame_camera_.x - 1.5f, (b.origin.y - frame_camera_.y) - b.origin.z, 3.0f, b.origin.z, vp);
            SDL_RenderFillRect(renderer_, &stem);
        }
    }
}

void Renderer25D::draw_health_bars(const ViewportTransform& vp) const {
    if (health_bars_.empty()) {
        return;
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

    for (const auto& cmd : health_bars_) {
        const float ds = effective_scale(cmd.world_pos.y);
        const float w = 64.0f * ds;
        const float h = 7.0f;
        const float vx = (cmd.world_pos.x - frame_camera_.x) - w * 0.5f;
        const float vy = (cmd.world_pos.y - frame_camera_.y) - cmd.world_pos.z - cmd.height * ds - 22.0f;

        const SDL_FRect bg = virtual_to_window(vx, vy, w, h, vp);
        SDL_SetRenderDrawColor(renderer_, 14, 16, 20, 205);
        SDL_RenderFillRect(renderer_, &bg);

        const float inner_x = vx + 1.0f;
        const float inner_y = vy + 1.0f;
        const float inner_w = std::max(0.0f, w - 2.0f);
        const float inner_h = std::max(1.0f, h - 2.0f);
        const float frac = std::clamp(cmd.fraction, 0.0f, 1.0f);

        if (cmd.downed) {
            if (frac > 0.0f) {
                const SDL_FRect fill = virtual_to_window(inner_x, inner_y, inner_w * frac, inner_h, vp);
                SDL_SetRenderDrawColor(renderer_, 230, 48, 52, 245);
                SDL_RenderFillRect(renderer_, &fill);
            }
            if (cmd.revive_fraction > 0.0f) {
                const float rev = std::clamp(cmd.revive_fraction, 0.0f, 1.0f);
                const float rev_y = vy + h + 2.0f;
                const float rev_h = 5.0f;
                const SDL_FRect rev_bg = virtual_to_window(vx, rev_y, w, rev_h, vp);
                SDL_SetRenderDrawColor(renderer_, 14, 16, 20, 200);
                SDL_RenderFillRect(renderer_, &rev_bg);

                const SDL_FRect rev_fill = virtual_to_window(inner_x, rev_y + 1.0f, inner_w * rev, rev_h - 2.0f, vp);
                SDL_SetRenderDrawColor(renderer_, 245, 250, 255, 250);
                SDL_RenderFillRect(renderer_, &rev_fill);

                SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 235);
                SDL_RenderRect(renderer_, &rev_bg);
            }
        } else {
            if (frac > 0.0f) {
                std::uint8_t r = 0;
                std::uint8_t g = 0;
                std::uint8_t b = 0;
                if (frac < 0.5f) {
                    const float t = frac * 2.0f;
                    r = static_cast<std::uint8_t>(235.0f + (245.0f - 235.0f) * t);
                    g = static_cast<std::uint8_t>(55.0f + (210.0f - 55.0f) * t);
                    b = 55;
                } else {
                    const float t = (frac - 0.5f) * 2.0f;
                    r = static_cast<std::uint8_t>(245.0f + (65.0f - 245.0f) * t);
                    g = static_cast<std::uint8_t>(210.0f + (225.0f - 210.0f) * t);
                    b = static_cast<std::uint8_t>(55.0f + (95.0f - 55.0f) * t);
                }
                const SDL_FRect fill = virtual_to_window(inner_x, inner_y, inner_w * frac, inner_h, vp);
                SDL_SetRenderDrawColor(renderer_, r, g, b, 245);
                SDL_RenderFillRect(renderer_, &fill);
            }
            const float temp_frac = std::clamp(cmd.temp_fraction, 0.0f, 1.0f - frac);
            if (temp_frac > 0.0f) {
                const SDL_FRect temp_fill =
                    virtual_to_window(inner_x + inner_w * frac, inner_y, inner_w * temp_frac, inner_h, vp);
                SDL_SetRenderDrawColor(renderer_, 105, 205, 255, 240);
                SDL_RenderFillRect(renderer_, &temp_fill);
            }
        }

        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 235);
        SDL_RenderRect(renderer_, &bg);
    }
}

void Renderer25D::end_frame() {
    const ViewportTransform vp = compute_viewport();

    // Clip gameplay rendering cleanly to the 16:9 virtual viewport
    const SDL_Rect clip_rect{
        static_cast<int>(std::floor(vp.offset_x)),
        static_cast<int>(std::floor(vp.offset_y)),
        static_cast<int>(std::ceil(vp.width)),
        static_cast<int>(std::ceil(vp.height))
    };
    SDL_SetRenderClipRect(renderer_, &clip_rect);

    // 1. Background parallax + ambient far dust + horizon depth vignette
    draw_background_parallax(vp);
    draw_particles(false, vp);
    draw_road_depth_vignette(vp);

    // 2. Flat ground obstacles (craters, cracks) sorted by ground Y and sized to match their footprint
    std::sort(ground_obstacles_.begin(), ground_obstacles_.end(),
              [](const auto& a, const auto& b) { return a.world_pos.y < b.world_pos.y; });
    for (const auto& obs : ground_obstacles_) {
        const float ds = effective_scale(obs.world_pos.y);
        const float target_base_w = obs.half_w * 2.15f * ds;
        const float w = target_base_w / std::max(0.15f, obs.texture->base_width_ratio);
        const float aspect = static_cast<float>(obs.texture->height) / static_cast<float>(std::max(1, obs.texture->width));
        const float h = w * aspect;
        const SDL_FRect dst = virtual_to_window(
            (obs.world_pos.x - frame_camera_.x) - w * obs.texture->anchor_x,
            (obs.world_pos.y - frame_camera_.y) - h * 0.5f,
            w, h, vp);
        SDL_RenderTexture(renderer_, obs.texture->texture, nullptr, &dst);
    }

    // 2b. Ground acid puddles (drawn flat over road/craters, beneath shadows & actors)
    if (acid_puddle_tex_ && acid_puddle_tex_->texture) {
        SDL_SetTextureBlendMode(acid_puddle_tex_->texture, SDL_BLENDMODE_BLEND);
        for (const auto& hz : hazards_) {
            if (hz.is_smoke) continue;
            const float ds = effective_scale(hz.world_pos.y);
            const float w = hz.radius_x * 2.15f * ds;
            const float h = hz.radius_y * 2.15f * ds;
            const SDL_FRect dst = virtual_to_window(
                (hz.world_pos.x - frame_camera_.x) - w * 0.5f, (hz.world_pos.y - frame_camera_.y) - h * 0.5f, w, h, vp);
            SDL_SetTextureAlphaMod(acid_puddle_tex_->texture,
                                   static_cast<std::uint8_t>(std::clamp(hz.fade, 0.0f, 1.0f) * 240.0f));
            SDL_RenderTexture(renderer_, acid_puddle_tex_->texture, nullptr, &dst);
        }
        SDL_SetTextureAlphaMod(acid_puddle_tex_->texture, 255);
    } else if (const TextureEntry* ellipse = cache_.shadow_texture(); ellipse && ellipse->texture) {
        SDL_SetTextureBlendMode(ellipse->texture, SDL_BLENDMODE_BLEND);
        for (const auto& hz : hazards_) {
            if (hz.is_smoke) continue;
            const float ds = effective_scale(hz.world_pos.y);
            const float w = hz.radius_x * 2.0f * ds;
            const float h = hz.radius_y * 2.0f * ds;
            const SDL_FRect dst = virtual_to_window(
                (hz.world_pos.x - frame_camera_.x) - w * 0.5f, (hz.world_pos.y - frame_camera_.y) - h * 0.5f, w, h, vp);
            SDL_SetTextureColorMod(ellipse->texture, 65, 235, 75);
            SDL_SetTextureAlphaMod(ellipse->texture, static_cast<std::uint8_t>(std::clamp(hz.fade, 0.0f, 1.0f) * 210.0f));
            SDL_RenderTexture(renderer_, ellipse->texture, nullptr, &dst);
        }
        SDL_SetTextureColorMod(ellipse->texture, 255, 255, 255);
        SDL_SetTextureAlphaMod(ellipse->texture, 255);
    }

    // 2c. Campaign extraction rescue beacons
    for (const auto& b : beacons_) {
        const float vx = b.world_x - frame_camera_.x;
        const float road_vy = b.road_y - frame_camera_.y;
        const float ds = effective_scale(b.road_y);
        const TextureEntry* btex = b.active ? beacon_active_tex_ : beacon_idle_tex_;
        const float beam_bottom_y = (btex && btex->texture) ? (road_vy - 78.0f * ds) : road_vy;

        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
        const SDL_Color col = b.active ? SDL_Color{75, 255, 130, 95} : SDL_Color{255, 215, 90, 55};
        SDL_SetRenderDrawColor(renderer_, col.r, col.g, col.b, col.a);
        const SDL_FRect beam = virtual_to_window(vx - 55.0f, 0.0f, 110.0f, beam_bottom_y, vp);
        SDL_RenderFillRect(renderer_, &beam);
        const SDL_FRect core = virtual_to_window(vx - 18.0f, 0.0f, 36.0f, beam_bottom_y, vp);
        SDL_SetRenderDrawColor(renderer_, col.r, col.g, col.b, static_cast<std::uint8_t>(col.a + 45));
        SDL_RenderFillRect(renderer_, &core);

        if (btex && btex->texture && btex->width > 0 && btex->height > 0) {
            draw_ground_shadow(Vec3{b.world_x, b.road_y, 0.0f}, 36.0f, 12.0f, vp);
            const float draw_h = 118.0f * ds;
            const float draw_w = draw_h * (static_cast<float>(btex->width) / static_cast<float>(btex->height));
            const SDL_FRect dst = virtual_to_window(
                vx - draw_w * btex->anchor_x,
                road_vy - draw_h + 6.0f * ds,
                draw_w, draw_h, vp);
            SDL_RenderTexture(renderer_, btex->texture, nullptr, &dst);
        }
    }

    // 3. Build unified Y-sorted draw list for vertical obstacles, pickups, sprites, and projectiles
    enum class DrawKind : std::uint8_t { VerticalObstacle, Pickup, Sprite, Projectile };
    struct SortItem {
        float sort_y = 0.0f;
        DrawKind kind = DrawKind::Sprite;
        std::size_t index = 0;
    };

    std::vector<SortItem> items;
    items.reserve(vertical_obstacles_.size() + pickups_.size() + sprites_.size() + projectiles_.size());
    for (std::size_t i = 0; i < vertical_obstacles_.size(); ++i) {
        items.push_back({vertical_obstacles_[i].world_pos.y, DrawKind::VerticalObstacle, i});
    }
    for (std::size_t i = 0; i < pickups_.size(); ++i) {
        items.push_back({pickups_[i].world_pos.y, DrawKind::Pickup, i});
    }
    for (std::size_t i = 0; i < sprites_.size(); ++i) {
        items.push_back({sprites_[i].world_pos.y, DrawKind::Sprite, i});
    }
    for (std::size_t i = 0; i < projectiles_.size(); ++i) {
        items.push_back({projectiles_[i].world_pos.y, DrawKind::Projectile, i});
    }

    std::stable_sort(items.begin(), items.end(), [](const SortItem& a, const SortItem& b) {
        return a.sort_y < b.sort_y;
    });

    // 4. Draw all shadows first on the ground plane so characters never clip over shadows awkwardly
    for (const auto& obs : vertical_obstacles_) {
        draw_ground_shadow(Vec3{obs.world_pos.x, obs.world_pos.y + obs.half_d * 0.3f, 0.0f},
                           obs.half_w * 1.15f, obs.half_d * 1.05f, vp);
    }
    for (const auto& pk : pickups_) {
        draw_ground_shadow(pk.world_pos, 26.0f, 9.0f, vp);
    }
    for (const auto& sp : sprites_) {
        if (sp.cast_shadow) {
            draw_ground_shadow(sp.world_pos, sp.shadow_radius_x, sp.shadow_radius_y, vp);
        }
    }
    for (const auto& proj : projectiles_) {
        if (proj.cast_shadow) {
            draw_ground_shadow(proj.world_pos, proj.radius * 1.4f, proj.radius * 0.55f, vp);
        }
    }

    // 5. Render Y-sorted gameplay objects
    for (const auto& item : items) {
        if (item.kind == DrawKind::VerticalObstacle) {
            const auto& obs = vertical_obstacles_[item.index];
            const float ds = effective_scale(obs.world_pos.y);
            // Scale obstacle so its ground-contact base matches its collision footprint width,
            // and anchor bottom edge at the front edge of the footprint (pos.y + half_d).
            const float target_base_w = obs.half_w * 2.0f * ds;
            const float w = target_base_w / std::max(0.15f, obs.texture->base_width_ratio);
            const float aspect =
                static_cast<float>(obs.texture->height) / static_cast<float>(std::max(1, obs.texture->width));
            const float h = w * aspect;
            const SDL_FRect dst = virtual_to_window(
                (obs.world_pos.x - frame_camera_.x) - w * obs.texture->anchor_x,
                ((obs.world_pos.y - frame_camera_.y) + obs.half_d) - h,
                w, h, vp);
            SDL_RenderTexture(renderer_, obs.texture->texture, nullptr, &dst);
        } else if (item.kind == DrawKind::Pickup) {
            const auto& pk = pickups_[item.index];
            const float ds = effective_scale(pk.world_pos.y);
            const ScreenPoint pt = project_world_to_virtual(pk.world_pos, frame_camera_.x, frame_camera_.y);
            const std::size_t kind_idx = static_cast<std::size_t>(pk.kind);
            const TextureEntry* tex = kind_idx < pickup_textures_.size() ? pickup_textures_[kind_idx] : nullptr;

            if (tex && tex->texture && tex->width > 0 && tex->height > 0) {
                float target_h = 48.0f * ds;
                if (pk.kind == PickupVisualKind::Grenade) {
                    target_h = 54.0f * ds;
                } else if (pk.kind == PickupVisualKind::Pills) {
                    target_h = 46.0f * ds;
                }
                const float aspect = static_cast<float>(tex->width) / static_cast<float>(tex->height);
                const float draw_h = target_h;
                const float draw_w = draw_h * aspect;
                const SDL_FRect dst = virtual_to_window(
                    pt.x - draw_w * tex->anchor_x,
                    pt.y - draw_h + 4.0f * ds,
                    draw_w, draw_h, vp);

                const float depth_t = depth_band_.normalized_depth(pk.world_pos.y);
                const float depth_shade = depth_scaling_enabled_ ? (0.88f + 0.12f * depth_t) : 1.0f;
                const auto shade = static_cast<std::uint8_t>(std::clamp(depth_shade * 255.0f, 0.0f, 255.0f));
                SDL_SetTextureColorMod(tex->texture, shade, shade, shade);
                SDL_RenderTexture(renderer_, tex->texture, nullptr, &dst);
                SDL_SetTextureColorMod(tex->texture, 255, 255, 255);
            } else {
                const float w = 48.0f * ds;
                const float h = 36.0f * ds;
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

                if (pk.kind == PickupVisualKind::Medkit) {
                    // Red first-aid box with white cross
                    const SDL_FRect box = virtual_to_window(pt.x - w * 0.5f, pt.y - h, w, h, vp);
                    SDL_SetRenderDrawColor(renderer_, 205, 42, 52, 255);
                    SDL_RenderFillRect(renderer_, &box);
                    SDL_SetRenderDrawColor(renderer_, 255, 255, 255, 235);
                    SDL_RenderRect(renderer_, &box);
                    const SDL_FRect bar_h = virtual_to_window(pt.x - 11.0f * ds, pt.y - h * 0.5f - 3.5f * ds,
                                                              22.0f * ds, 7.0f * ds, vp);
                    const SDL_FRect bar_v = virtual_to_window(pt.x - 3.5f * ds, pt.y - h * 0.5f - 11.0f * ds,
                                                              7.0f * ds, 22.0f * ds, vp);
                    SDL_RenderFillRect(renderer_, &bar_h);
                    SDL_RenderFillRect(renderer_, &bar_v);
                } else if (pk.kind == PickupVisualKind::Ammo) {
                    // Olive military ammo crate with lid + 3 golden brass bullet cartridges
                    const SDL_FRect box = virtual_to_window(pt.x - w * 0.5f, pt.y - h, w, h, vp);
                    SDL_SetRenderDrawColor(renderer_, 92, 82, 46, 255);
                    SDL_RenderFillRect(renderer_, &box);
                    const SDL_FRect lid = virtual_to_window(pt.x - w * 0.5f, pt.y - h, w, 7.0f * ds, vp);
                    SDL_SetRenderDrawColor(renderer_, 62, 54, 30, 255);
                    SDL_RenderFillRect(renderer_, &lid);
                    SDL_SetRenderDrawColor(renderer_, 240, 200, 80, 240);
                    SDL_RenderRect(renderer_, &box);
                    // 3 brass cartridges with copper tips
                    for (int b = -1; b <= 1; ++b) {
                        const float bx = pt.x + static_cast<float>(b) * 11.0f * ds;
                        const SDL_FRect casing = virtual_to_window(bx - 3.0f * ds, pt.y - 20.0f * ds, 6.0f * ds, 14.0f * ds, vp);
                        SDL_SetRenderDrawColor(renderer_, 245, 205, 70, 255);
                        SDL_RenderFillRect(renderer_, &casing);
                        const SDL_FRect tip = virtual_to_window(bx - 2.0f * ds, pt.y - 25.0f * ds, 4.0f * ds, 5.0f * ds, vp);
                        SDL_SetRenderDrawColor(renderer_, 215, 115, 45, 255);
                        SDL_RenderFillRect(renderer_, &tip);
                    }
                } else if (pk.kind == PickupVisualKind::Pills) {
                    // Bright white/blue pill bottle with amber cap & orange/white capsule icon
                    const float bw = 30.0f * ds;
                    const float bh = 38.0f * ds;
                    const SDL_FRect bottle = virtual_to_window(pt.x - bw * 0.5f, pt.y - bh + 6.0f * ds, bw, bh - 6.0f * ds, vp);
                    SDL_SetRenderDrawColor(renderer_, 220, 242, 255, 255);
                    SDL_RenderFillRect(renderer_, &bottle);
                    const SDL_FRect cap = virtual_to_window(pt.x - bw * 0.42f, pt.y - bh, bw * 0.84f, 8.0f * ds, vp);
                    SDL_SetRenderDrawColor(renderer_, 50, 175, 235, 255);
                    SDL_RenderFillRect(renderer_, &cap);
                    // Two-tone capsule across label
                    const SDL_FRect cap_l = virtual_to_window(pt.x - 9.0f * ds, pt.y - 19.0f * ds, 9.0f * ds, 7.0f * ds, vp);
                    const SDL_FRect cap_r = virtual_to_window(pt.x, pt.y - 19.0f * ds, 9.0f * ds, 7.0f * ds, vp);
                    SDL_SetRenderDrawColor(renderer_, 245, 115, 45, 255);
                    SDL_RenderFillRect(renderer_, &cap_l);
                    SDL_SetRenderDrawColor(renderer_, 45, 155, 230, 255);
                    SDL_RenderFillRect(renderer_, &cap_r);
                    SDL_SetRenderDrawColor(renderer_, 45, 130, 185, 240);
                    SDL_RenderRect(renderer_, &bottle);
                } else {
                    // Tactical green grenade box + round grenade body & yellow pin/spoon
                    const SDL_FRect box = virtual_to_window(pt.x - w * 0.5f, pt.y - h, w, h, vp);
                    SDL_SetRenderDrawColor(renderer_, 46, 78, 44, 255);
                    SDL_RenderFillRect(renderer_, &box);
                    SDL_SetRenderDrawColor(renderer_, 165, 220, 110, 230);
                    SDL_RenderRect(renderer_, &box);
                    // Grenade body + fuse + yellow safety ring
                    const SDL_FRect body = virtual_to_window(pt.x - 9.0f * ds, pt.y - 24.0f * ds, 18.0f * ds, 18.0f * ds, vp);
                    SDL_SetRenderDrawColor(renderer_, 115, 175, 75, 255);
                    SDL_RenderFillRect(renderer_, &body);
                    const SDL_FRect fuse = virtual_to_window(pt.x - 4.0f * ds, pt.y - 30.0f * ds, 8.0f * ds, 6.0f * ds, vp);
                    SDL_SetRenderDrawColor(renderer_, 190, 195, 200, 255);
                    SDL_RenderFillRect(renderer_, &fuse);
                    const SDL_FRect pin = virtual_to_window(pt.x + 4.0f * ds, pt.y - 31.0f * ds, 7.0f * ds, 7.0f * ds, vp);
                    SDL_SetRenderDrawColor(renderer_, 255, 220, 55, 255);
                    SDL_RenderRect(renderer_, &pin);
                }
            }
        } else if (item.kind == DrawKind::Sprite) {
            const auto& sp = sprites_[item.index];
            const float ds = effective_scale(sp.world_pos.y) * sp.base_scale;
            const float fs = static_cast<float>(sp.clip->frame_size);
            const float dst_w = fs * ds;
            const float dst_h = fs * ds;

            const ScreenPoint pt = project_world_to_virtual(sp.world_pos, frame_camera_.x, frame_camera_.y);
            const SDL_FRect src{static_cast<float>(sp.frame_index) * fs, 0.0f, fs, fs};
            // Anchor character boots near the front edge of their footprint box
            const float foot_y = pt.y + sp.footprint_half_d * 0.7f;
            const SDL_FRect dst = virtual_to_window(pt.x - dst_w * 0.5f, foot_y - dst_h, dst_w, dst_h, vp);

            SDL_Texture* tex = sp.clip->texture->texture;
            // Gentle atmospheric depth tint (slightly cooler/darker at the far curb)
            const float depth_t = depth_band_.normalized_depth(sp.world_pos.y);
            const float depth_shade = depth_scaling_enabled_ ? (0.86f + 0.14f * depth_t) : 1.0f;
            const auto r = static_cast<std::uint8_t>(std::min(255.0f, sp.tint.r * depth_shade + sp.hit_flash * 120.0f));
            const auto g = static_cast<std::uint8_t>(std::min(255.0f, sp.tint.g * depth_shade * (1.0f - sp.hit_flash * 0.45f)));
            const auto b = static_cast<std::uint8_t>(std::min(255.0f, sp.tint.b * depth_shade * (1.0f - sp.hit_flash * 0.45f)));

            SDL_SetTextureColorMod(tex, r, g, b);
            SDL_SetTextureAlphaMod(tex, sp.tint.a);
            SDL_RenderTextureRotated(renderer_, tex, &src, &dst, 0.0, nullptr,
                                     sp.facing_right ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL);
            SDL_SetTextureColorMod(tex, 255, 255, 255);
            SDL_SetTextureAlphaMod(tex, 255);
        } else {
            const auto& proj = projectiles_[item.index];
            const float ds = effective_scale(proj.world_pos.y);
            const ScreenPoint pt = project_world_to_virtual(proj.world_pos, frame_camera_.x, frame_camera_.y);
            const std::size_t kind_idx = static_cast<std::size_t>(proj.kind);
            const TextureEntry* tex = kind_idx < projectile_textures_.size() ? projectile_textures_[kind_idx] : nullptr;

            if (tex && tex->texture && tex->width > 0 && tex->height > 0) {
                const float aspect = static_cast<float>(tex->width) / static_cast<float>(tex->height);
                float draw_w = 0.0f;
                float draw_h = 0.0f;
                if (proj.kind == ProjectileVisualKind::VenomBall) {
                    draw_w = 42.0f * ds;
                    draw_h = draw_w / std::max(0.1f, aspect);
                } else if (proj.kind == ProjectileVisualKind::AirstrikeBomb) {
                    draw_h = 56.0f * ds;
                    draw_w = draw_h * aspect;
                } else if (proj.kind == ProjectileVisualKind::SmokeGrenade) {
                    draw_h = 32.0f * ds;
                    draw_w = draw_h * aspect;
                } else {
                    draw_h = 28.0f * ds;
                    draw_w = draw_h * aspect;
                }

                const SDL_FRect dst = virtual_to_window(pt.x - draw_w * 0.5f, pt.y - draw_h * 0.5f, draw_w, draw_h, vp);
                const SDL_FlipMode flip =
                    (proj.kind == ProjectileVisualKind::VenomBall && !proj.facing_right) ? SDL_FLIP_HORIZONTAL
                                                                                          : SDL_FLIP_NONE;
                SDL_RenderTextureRotated(renderer_, tex->texture, nullptr, &dst,
                                         static_cast<double>(proj.rotation_deg), nullptr, flip);
            } else {
                const float r = proj.radius * ds;
                SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer_, proj.color.r, proj.color.g, proj.color.b, proj.color.a);
                const SDL_FRect dst = virtual_to_window(pt.x - r, pt.y - r, r * 2.0f, r * 2.0f, vp);
                SDL_RenderFillRect(renderer_, &dst);
            }
        }
    }

    // 6. Bullet tracers & additive glows (muzzle flashes, explosions)
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_ADD);
    for (const auto& tr : tracers_) {
        const ScreenPoint p0 = project_world_to_virtual(tr.start, frame_camera_.x, frame_camera_.y);
        const ScreenPoint p1 = project_world_to_virtual(tr.end, frame_camera_.x, frame_camera_.y);
        const float min_x = std::min(p0.x, p1.x);
        const float len = std::max(4.0f, std::abs(p1.x - p0.x));
        SDL_SetRenderDrawColor(renderer_, tr.color.r, tr.color.g, tr.color.b, tr.color.a);
        const SDL_FRect beam = virtual_to_window(min_x, p0.y - tr.thickness * 0.5f, len, tr.thickness, vp);
        SDL_RenderFillRect(renderer_, &beam);
    }

    if (const TextureEntry* glow = cache_.glow_texture(); glow && glow->texture) {
        for (const auto& g : glows_) {
            const float ds = effective_scale(g.world_pos.y);
            const float rad = g.radius * ds;
            const ScreenPoint pt = project_world_to_virtual(g.world_pos, frame_camera_.x, frame_camera_.y);
            SDL_SetTextureColorMod(glow->texture, g.color.r, g.color.g, g.color.b);
            SDL_SetTextureAlphaMod(glow->texture, g.color.a);
            const SDL_FRect dst = virtual_to_window(pt.x - rad, pt.y - rad, rad * 2.0f, rad * 2.0f, vp);
            SDL_RenderTexture(renderer_, glow->texture, nullptr, &dst);
        }
        SDL_SetTextureColorMod(glow->texture, 255, 255, 255);
        SDL_SetTextureAlphaMod(glow->texture, 255);
    }

    // 6b. Billowing smoke grenade clouds (layered translucent puffs partially enveloping entities)
    if (smoke_puff_tex_ && smoke_puff_tex_->texture) {
        SDL_SetTextureBlendMode(smoke_puff_tex_->texture, SDL_BLENDMODE_BLEND);
        for (const auto& hz : hazards_) {
            if (!hz.is_smoke) continue;
            const float ds = effective_scale(hz.world_pos.y);
            const float fade = std::clamp(hz.fade, 0.0f, 1.0f);
            const float offsets[][3] = {
                {-0.46f, -40.0f, 0.78f}, {0.0f, -60.0f, 0.98f}, {0.46f, -36.0f, 0.80f},
                {-0.20f, -18.0f, 0.88f}, {0.24f, -20.0f, 0.86f}
            };
            for (int i = 0; i < 5; ++i) {
                const auto& o = offsets[i];
                const float w = hz.radius_x * 1.15f * o[2] * ds;
                const float h = w * (static_cast<float>(smoke_puff_tex_->height) /
                                     static_cast<float>(std::max(1, smoke_puff_tex_->width)));
                const float cx = (hz.world_pos.x - frame_camera_.x) + hz.radius_x * o[0] * ds;
                const float cy = (hz.world_pos.y - frame_camera_.y) + o[1] * ds;
                const SDL_FRect dst = virtual_to_window(cx - w * 0.5f, cy - h * 0.5f, w, h, vp);
                SDL_SetTextureAlphaMod(smoke_puff_tex_->texture, static_cast<std::uint8_t>(fade * 195.0f));
                SDL_RenderTextureRotated(renderer_, smoke_puff_tex_->texture, nullptr, &dst, 0.0, nullptr,
                                         (i % 2 == 1) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
            }
        }
        SDL_SetTextureAlphaMod(smoke_puff_tex_->texture, 255);
    } else if (const TextureEntry* puff = cache_.shadow_texture(); puff && puff->texture) {
        SDL_SetTextureBlendMode(puff->texture, SDL_BLENDMODE_BLEND);
        for (const auto& hz : hazards_) {
            if (!hz.is_smoke) continue;
            const float ds = effective_scale(hz.world_pos.y);
            const float fade = std::clamp(hz.fade, 0.0f, 1.0f);
            const float offsets[][3] = {
                {-0.42f, -34.0f, 0.72f}, {0.0f, -52.0f, 0.90f}, {0.42f, -30.0f, 0.74f},
                {-0.18f, -14.0f, 0.82f}, {0.22f, -16.0f, 0.80f}
            };
            for (const auto& o : offsets) {
                const float w = hz.radius_x * 1.45f * o[2] * ds;
                const float h = hz.radius_y * 2.4f * o[2] * ds;
                const float cx = (hz.world_pos.x - frame_camera_.x) + hz.radius_x * o[0] * ds;
                const float cy = (hz.world_pos.y - frame_camera_.y) + o[1] * ds;
                const SDL_FRect dst = virtual_to_window(cx - w * 0.5f, cy - h * 0.5f, w, h, vp);
                SDL_SetTextureColorMod(puff->texture, 185, 198, 214);
                SDL_SetTextureAlphaMod(puff->texture, static_cast<std::uint8_t>(fade * 145.0f));
                SDL_RenderTexture(renderer_, puff->texture, nullptr, &dst);
            }
        }
        SDL_SetTextureColorMod(puff->texture, 255, 255, 255);
        SDL_SetTextureAlphaMod(puff->texture, 255);
    }

    // 7. Foreground parallax occluders & foreground embers
    draw_foreground_occluders(vp);
    draw_particles(true, vp);

    // 8. Optional 2.5D debug overlay
    draw_debug(vp);

    // 9. Overhead health bars (drawn after foreground occluders so they are never occluded)
    draw_health_bars(vp);

    SDL_SetRenderClipRect(renderer_, nullptr);
}

} // namespace undying::client
