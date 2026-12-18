#include "render/SceneVisuals.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iterator>

namespace undying::client {

AnimationCache::AnimationCache(TextureCache& textures) : textures_(textures) {}

const SpriteAnimationSet* AnimationCache::get(const std::string& sprite_dir) {
    if (sprite_dir.empty()) {
        return nullptr;
    }
    if (auto it = sets_.find(sprite_dir); it != sets_.end()) {
        return &it->second;
    }
    SpriteAnimationSet set;
    set.load_directory(textures_, sprite_dir);
    auto [it, _] = sets_.emplace(sprite_dir, std::move(set));
    return &it->second;
}

void AnimationCache::clear() {
    sets_.clear();
}

void SceneVfx::clear() {
    glows_.clear();
    tracers_.clear();
}

void SceneVfx::add_glow(const TimedVfx& glow) {
    glows_.push_back(glow);
}

void SceneVfx::add_tracer(const TimedTracer& tracer) {
    tracers_.push_back(tracer);
}

void SceneVfx::update(float dt) {
    for (auto it = glows_.begin(); it != glows_.end();) {
        it->remaining -= dt;
        it = (it->remaining <= 0.0f) ? glows_.erase(it) : std::next(it);
    }
    for (auto it = tracers_.begin(); it != tracers_.end();) {
        it->remaining -= dt;
        it = (it->remaining <= 0.0f) ? tracers_.erase(it) : std::next(it);
    }
}

void SceneVfx::submit(Renderer25D& renderer) const {
    for (const auto& g : glows_) {
        const float ratio = std::clamp(g.remaining / std::max(0.001f, g.duration), 0.0f, 1.0f);
        SDL_Color c = g.color;
        c.a = static_cast<std::uint8_t>(static_cast<float>(g.color.a) * ratio);
        renderer.submit_glow({g.pos, g.radius * (1.25f - 0.25f * ratio), c});
    }
    for (const auto& tr : tracers_) {
        renderer.submit_tracer({tr.start, tr.end, tr.color, 3.0f});
    }
}

std::vector<VisualObstacle> load_map_obstacles(const MapDef& map, TextureCache& textures) {
    std::vector<VisualObstacle> out;
    out.reserve(map.obstacles.size());
    for (const auto& obs_def : map.obstacles) {
        VisualObstacle vo;
        vo.def = obs_def;
        vo.flat_on_ground = !obs_def.blocks_bullets;
        if (!map.theme_dir.empty()) {
            const std::filesystem::path rel =
                std::filesystem::path(map.theme_dir) / "Bright" / (obs_def.kind + ".png");
            vo.texture = textures.load_trimmed(rel, SDL_SCALEMODE_NEAREST);
        }
        out.push_back(vo);
    }
    return out;
}

void submit_map_obstacles(Renderer25D& renderer, const std::vector<VisualObstacle>& obstacles) {
    for (const auto& obs : obstacles) {
        if (obs.texture) {
            renderer.submit_obstacle(
                {obs.texture, Vec3{obs.def.x, obs.def.y, 0.0f}, obs.def.half_w, obs.def.half_d, obs.flat_on_ground});
        }
        renderer.submit_debug_box(
            {FootprintBox{Vec3{obs.def.x, obs.def.y, 0.0f}, obs.def.half_w, obs.def.half_d,
                          obs.flat_on_ground ? 12.0f : 72.0f},
             SDL_Color{255, 175, 50, 200}});
    }
}

} // namespace undying::client
