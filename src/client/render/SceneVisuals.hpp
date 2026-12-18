#pragma once

#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"
#include "render/Renderer25D.hpp"
#include "render/SpriteSheet.hpp"
#include "render/TextureCache.hpp"

#include <SDL3/SDL.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace undying::client {

inline constexpr float kMaxThrowChargeSec = 1.15f;

/// Lazily loads and caches `SpriteAnimationSet` instances keyed by sprite directory.
class AnimationCache {
public:
    explicit AnimationCache(TextureCache& textures);

    const SpriteAnimationSet* get(const std::string& sprite_dir);
    void clear();

private:
    TextureCache& textures_;
    std::unordered_map<std::string, SpriteAnimationSet> sets_;
};

struct VisualObstacle {
    ObstaclePlacement def{};
    const TextureEntry* texture = nullptr;
    bool flat_on_ground = true;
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

/// Manages transient additive glow bursts and bullet/spray tracers for a scene.
class SceneVfx {
public:
    void clear();
    void add_glow(const TimedVfx& glow);
    void add_tracer(const TimedTracer& tracer);
    void update(float dt);
    void submit(Renderer25D& renderer) const;

private:
    std::vector<TimedVfx> glows_;
    std::vector<TimedTracer> tracers_;
};

/// Resolves obstacle textures and ground-flatness flags for all placements on `map`.
std::vector<VisualObstacle> load_map_obstacles(const MapDef& map, TextureCache& textures);

/// Submits obstacle sprites and debug footprint boxes to `renderer`.
void submit_map_obstacles(Renderer25D& renderer, const std::vector<VisualObstacle>& obstacles);

} // namespace undying::client
