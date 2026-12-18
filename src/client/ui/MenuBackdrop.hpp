#pragma once

#include "content/ContentRegistry.hpp"
#include "render/Renderer25D.hpp"
#include "render/SceneVisuals.hpp"
#include "render/SpriteSheet.hpp"

#include <string>
#include <vector>

namespace undying::client::ui {

/// Animated parallax street & patrolling infected backdrop rendered behind menu screens.
class MenuBackdrop {
public:
    void apply(const ContentRegistry& registry, Renderer25D& renderer, AnimationCache& anims, int map_idx,
               int difficulty_idx);
    void restore_default(const ContentRegistry& registry, Renderer25D& renderer, AnimationCache& anims);
    void render(Renderer25D& renderer, AnimationCache& anims, float dt);
    void clear();

private:
    struct DecorZombie {
        std::string sprite_dir;
        float rel_x = 0.0f;
        float y = 960.0f;
        float world_vel_x = 0.0f;
        float base_scale = 2.0f;
        bool facing_right = true;
        AnimationPlayer anim;
    };

    void populate_zombies(const ContentRegistry& registry, AnimationCache& anims, const MapDef& map,
                          std::size_t count);

    Camera25D camera_{};
    std::vector<DecorZombie> zombies_;
};

} // namespace undying::client::ui
