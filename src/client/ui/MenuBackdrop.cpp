#include "ui/MenuBackdrop.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace undying::client::ui {

namespace {

std::size_t menu_zombie_count_for_difficulty(int difficulty_idx) noexcept {
    switch (difficulty_idx) {
        case 0: return 5;
        case 1: return 11;
        case 2: return 18;
        case 3: return 28;
        default: return 11;
    }
}

} // namespace

void MenuBackdrop::clear() {
    zombies_.clear();
}

void MenuBackdrop::populate_zombies(const ContentRegistry& registry, AnimationCache& anims, const MapDef& map,
                                    std::size_t count) {
    zombies_.clear();
    if (registry.enemies().empty() || count == 0) {
        return;
    }

    const float road_min = map.road_y_min;
    const float road_max = map.road_y_max;
    const float road_span = std::max(20.0f, road_max - road_min);

    struct Preset {
        const char* id;
        float rel_x;
        float y_frac;
        float vel_x;
        const char* clip;
        float fps;
        float phase_offset;
    };
    constexpr std::array<Preset, 11> presets{{
        {"zombie", 120.0f, 0.22f, -34.0f, "Walk", 8.0f, 0.10f},
        {"zombie", 340.0f, 0.78f, 58.0f, "Walk", 8.5f, 0.45f},
        {"zombie", 520.0f, 0.42f, -26.0f, "Walk", 7.5f, 0.80f},
        {"jumper", 760.0f, 0.65f, 88.0f, "Run", 10.5f, 0.25f},
        {"zombie", 980.0f, 0.18f, -42.0f, "Walk", 8.0f, 0.60f},
        {"witch", 1180.0f, 0.34f, 0.0f, "Idle", 6.5f, 0.15f},
        {"zombie", 1360.0f, 0.86f, -30.0f, "Walk", 7.8f, 0.55f},
        {"spear", 1560.0f, 0.50f, -38.0f, "Walk", 8.2f, 0.35f},
        {"zombie", 1740.0f, 0.28f, 64.0f, "Walk", 9.0f, 0.90f},
        {"venom", 1920.0f, 0.72f, -28.0f, "Walk", 7.5f, 0.20f},
        {"zombie", 2060.0f, 0.56f, -46.0f, "Walk", 8.5f, 0.70f},
    }};

    const EnemyDef& fallback_def = registry.enemies().front();
    auto spawn_decor = [&](const char* req_id, float rel_x, float y_frac, float vel_x, const char* clip, float fps,
                           float phase_offset) {
        const EnemyDef* edef = registry.find_enemy(req_id);
        if (!edef) {
            edef = &fallback_def;
        }
        const SpriteAnimationSet* set = anims.get(edef->sprite_dir);
        if (!set) {
            return;
        }

        const auto* idle = set->find_or_fallback("Idle");
        DecorZombie z;
        z.sprite_dir = edef->sprite_dir;
        z.rel_x = rel_x;
        const float bottom_margin = std::min(56.0f, road_span * 0.20f);
        z.y = road_min + 10.0f + std::max(0.0f, road_span - 10.0f - bottom_margin) * y_frac;
        z.world_vel_x = vel_x;
        z.facing_right = (vel_x > 0.0f);
        z.base_scale = (idle && idle->frame_size <= 96) ? 2.15f : 2.0f;
        z.anim.play(clip, true, fps, true);
        z.anim.update(phase_offset, *set);
        zombies_.push_back(std::move(z));
    };

    if (count <= presets.size()) {
        for (std::size_t i = 0; i < count; ++i) {
            const auto& p = presets[(i * presets.size()) / count];
            spawn_decor(p.id, p.rel_x, p.y_frac, p.vel_x, p.clip, p.fps, p.phase_offset);
        }
        return;
    }

    for (const auto& p : presets) {
        spawn_decor(p.id, p.rel_x, p.y_frac, p.vel_x, p.clip, p.fps, p.phase_offset);
    }

    std::uint32_t rng = 0x5A17D3ADu;
    auto next_u32 = [&rng]() -> std::uint32_t {
        rng = rng * 1664525u + 1013904223u;
        return rng;
    };
    auto next_unit = [&next_u32]() -> float {
        return static_cast<float>((next_u32() >> 8) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    };

    constexpr std::array<const char*, 6> weighted_ids{{"zombie", "zombie", "zombie", "jumper", "spear", "venom"}};
    for (std::size_t i = presets.size(); i < count; ++i) {
        const char* eid = weighted_ids[next_u32() % weighted_ids.size()];
        const float rel_x = -180.0f + next_unit() * 2280.0f;
        const float y_frac = 0.1f + next_unit() * 0.8f;
        const bool right = (next_u32() & 1u) != 0;
        const bool is_jumper = (std::strcmp(eid, "jumper") == 0);
        const float speed = is_jumper ? (80.0f + next_unit() * 15.0f) : (25.0f + next_unit() * 40.0f);
        const float vel_x = right ? speed : -speed;
        const char* clip = is_jumper ? "Run" : "Walk";
        const float fps = is_jumper ? (9.5f + next_unit() * 1.5f) : (7.2f + next_unit() * 1.8f);
        const float phase = next_unit();
        spawn_decor(eid, rel_x, y_frac, vel_x, clip, fps, phase);
    }
}

void MenuBackdrop::apply(const ContentRegistry& registry, Renderer25D& renderer, AnimationCache& anims, int map_idx,
                         int difficulty_idx) {
    if (registry.maps().empty()) {
        return;
    }
    const int max_idx = static_cast<int>(registry.maps().size()) - 1;
    const int clamped_idx = std::clamp(map_idx, 0, max_idx);
    const auto& map = registry.maps()[static_cast<std::size_t>(clamped_idx)];
    renderer.set_map(map, registry.gameplay_config());
    renderer.set_mood_pale_blend(0.35f);
    renderer.set_debug_overlay(false);
    camera_.map_width = map.width;
    camera_.circular_wrap = true;
    populate_zombies(registry, anims, map, menu_zombie_count_for_difficulty(difficulty_idx));
}

void MenuBackdrop::restore_default(const ContentRegistry& registry, Renderer25D& renderer, AnimationCache& anims) {
    apply(registry, renderer, anims, 0, 1);
}

void MenuBackdrop::render(Renderer25D& renderer, AnimationCache& anims, float dt) {
    constexpr float kMenuCamSpeed = 45.0f;
    const float clamped_dt = std::min(dt, 0.1f);
    renderer.update_ambient(clamped_dt);
    camera_.x += kMenuCamSpeed * clamped_dt;
    if (camera_.x > 1920.0f) {
        camera_.x -= 1920.0f;
    }

    renderer.begin_frame(camera_);
    for (auto& z : zombies_) {
        // Move relative to the scrolling camera so zombie feet track the road without sliding
        z.rel_x += (z.world_vel_x - kMenuCamSpeed) * clamped_dt;
        if (z.rel_x < -180.0f) {
            z.rel_x += 2280.0f;
        } else if (z.rel_x > 2100.0f) {
            z.rel_x -= 2280.0f;
        }

        const SpriteAnimationSet* set = anims.get(z.sprite_dir);
        if (!set) {
            continue;
        }
        z.anim.update(clamped_dt, *set);
        const auto* clip = set->find_or_fallback(z.anim.current_clip(), "Idle");
        if (!clip) {
            continue;
        }

        const Vec3 world_pos{camera_.x + z.rel_x, z.y, 0.0f};
        renderer.submit_sprite({clip, z.anim.current_frame(), world_pos, z.base_scale, 12.0f, z.facing_right, true,
                                30.0f, 10.0f, 0.0f, SDL_Color{225, 228, 236, 255}});
    }
    renderer.end_frame();
}

} // namespace undying::client::ui
