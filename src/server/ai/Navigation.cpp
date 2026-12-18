#include "ai/Navigation.hpp"

#include "world/MapSpatial.hpp"

#include <algorithm>
#include <cmath>

namespace undying::server::ai {

float delta_x(const MapDef& map, float from_x, float to_x) noexcept {
    return undying::map_delta_x(map, from_x, to_x);
}

const ObstaclePlacement* find_blocking_obstacle(const MapDef& map, const FootprintBox& box) noexcept {
    return undying::find_blocking_obstacle(map, box);
}

bool collides_any_obstacle(const MapDef& map, const FootprintBox& box) noexcept {
    return undying::collides_any_obstacle(map, box);
}

Vec3 find_clear_spawn(const MapDef& map, Vec3 desired, float half_w, float half_d, float height) noexcept {
    return undying::find_clear_spawn(map, desired, half_w, half_d, height);
}

float pick_offlane_y(const MapDef& map, float target_y, float preferred_offset) noexcept {
    float candidate = std::clamp(target_y + preferred_offset, map.road_y_min, map.road_y_max);
    if (std::abs(preferred_offset) >= 40.0f && std::abs(candidate - target_y) < 32.0f) {
        candidate = std::clamp(target_y - preferred_offset, map.road_y_min, map.road_y_max);
    }
    return candidate;
}

float compute_initial_flank_offset(std::uint32_t entity_id, std::uint32_t seed,
                                   std::string_view behavior_profile) noexcept {
    const std::uint32_t h = entity_id * 2654435761u ^ seed;
    const float sign = ((entity_id % 2u) == 0u) ? 1.0f : -1.0f;
    const float frac = static_cast<float>((h >> 8) % 100u) / 100.0f;
    if (behavior_profile == "leap_pinner") {
        return sign * (62.0f + 26.0f * frac);
    }
    if (behavior_profile == "corrosive_spitter") {
        return sign * (58.0f + 28.0f * frac);
    }
    if (behavior_profile == "scream_summoner") {
        return sign * (56.0f + 28.0f * frac);
    }
    if (behavior_profile == "frontal_guard_charger") {
        return sign * (18.0f + 16.0f * frac);
    }
    constexpr float kCommonSlots[5] = {-62.0f, 58.0f, -34.0f, 36.0f, 0.0f};
    return kCommonSlots[entity_id % 5u] + (frac - 0.5f) * 14.0f;
}

void compute_steering(const MapDef& map, const SimActor& actor, ActorAIState& nav, float dx_target, float dy_target,
                      float speed, float dt, float depth_ratio, float& out_mx, float& out_my) noexcept {
    nav.nav_detour_timer = std::max(0.0f, nav.nav_detour_timer - dt);

    float mx = (std::abs(dx_target) > 4.0f) ? (dx_target > 0.0f ? 1.0f : -1.0f) : 0.0f;
    float my = (std::abs(dy_target) > 4.0f) ? std::clamp(dy_target / 28.0f, -1.0f, 1.0f) : 0.0f;

    auto rel_x_to = [&](float target_x) -> float { return delta_x(map, actor.pos.x, target_x); };

    // 1. Horizontal lookahead probe: find nearest obstacle blocking our X path
    const ObstaclePlacement* blocking_obs = nullptr;
    if (mx != 0.0f) {
        const float lookahead_x = std::max(actor.half_w + 18.0f, speed * dt * 2.5f);
        const float swept_min_x = (mx > 0.0f) ? -actor.half_w : (-actor.half_w - lookahead_x);
        const float swept_max_x = (mx > 0.0f) ? (actor.half_w + lookahead_x) : actor.half_w;
        float best_dist = 1e18f;

        for (const auto& obs : map.obstacles) {
            const float obs_h = obs.blocks_bullets ? 72.0f : 12.0f;
            if (actor.pos.z >= obs_h) continue;
            const float rel_x = rel_x_to(obs.x);
            if (rel_x * mx <= -obs.half_w) continue;
            const bool overlap_x = (swept_min_x < rel_x + obs.half_w) && (swept_max_x > rel_x - obs.half_w);
            const bool overlap_y =
                (actor.pos.y - actor.half_d < obs.y + obs.half_d) && (actor.pos.y + actor.half_d > obs.y - obs.half_d);
            if (overlap_x && overlap_y && std::abs(rel_x) < best_dist) {
                best_dist = std::abs(rel_x);
                blocking_obs = &obs;
            }
        }
    }

    if (blocking_obs) {
        constexpr float kLaneMargin = 6.0f;
        constexpr float kPassClearance = 4.0f;
        const float raw_top = blocking_obs->y - blocking_obs->half_d - actor.half_d - kLaneMargin;
        const float raw_bot = blocking_obs->y + blocking_obs->half_d + actor.half_d + kLaneMargin;
        const float y_top = std::clamp(raw_top, map.road_y_min, map.road_y_max);
        const float y_bot = std::clamp(raw_bot, map.road_y_min, map.road_y_max);

        const bool top_ok =
            (y_top <= blocking_obs->y - blocking_obs->half_d - actor.half_d - kPassClearance) &&
            !undying::collides_any_obstacle(map, FootprintBox{Vec3{blocking_obs->x, y_top, actor.pos.z}, actor.half_w,
                                                              actor.half_d + kPassClearance, actor.height});
        const bool bot_ok =
            (y_bot >= blocking_obs->y + blocking_obs->half_d + actor.half_d + kPassClearance) &&
            !undying::collides_any_obstacle(map, FootprintBox{Vec3{blocking_obs->x, y_bot, actor.pos.z}, actor.half_w,
                                                              actor.half_d + kPassClearance, actor.height});

        float chosen_y = actor.pos.y;
        const float target_y = actor.pos.y + dy_target;
        if (top_ok && !bot_ok) {
            chosen_y = y_top;
        } else if (bot_ok && !top_ok) {
            chosen_y = y_bot;
        } else if (top_ok && bot_ok) {
            if (nav.nav_detour_timer > 0.0f) {
                // Keep hysteresis with current detour so we don't flip mid-bypass
                chosen_y = (std::abs(y_top - nav.nav_detour_y) <= std::abs(y_bot - nav.nav_detour_y)) ? y_top : y_bot;
            } else {
                const float cost_top = std::abs(y_top - actor.pos.y) + 0.25f * std::abs(y_top - target_y);
                const float cost_bot = std::abs(y_bot - actor.pos.y) + 0.25f * std::abs(y_bot - target_y);
                chosen_y = (cost_top <= cost_bot) ? y_top : y_bot;
            }
        } else {
            // Both lanes tight: bias toward whichever road edge gives more clearance
            chosen_y = (std::abs(map.road_y_min - blocking_obs->y) >= std::abs(map.road_y_max - blocking_obs->y))
                           ? map.road_y_min
                           : map.road_y_max;
        }

        nav.nav_detour_y = chosen_y;
        nav.nav_detour_timer = 0.45f;
    } else if (nav.nav_detour_timer > 0.0f) {
        // Release detour early once we've cleared every obstacle's X-span
        bool alongside_obstacle = false;
        for (const auto& obs : map.obstacles) {
            const float rel_x = rel_x_to(obs.x);
            if (std::abs(rel_x) < obs.half_w + actor.half_w + 6.0f) {
                alongside_obstacle = true;
                break;
            }
        }
        if (!alongside_obstacle) {
            nav.nav_detour_timer = 0.0f;
        }
    }

    // 2. Apply active horizontal detour
    if (nav.nav_detour_timer > 0.0f) {
        const float dy_detour = nav.nav_detour_y - actor.pos.y;
        if (std::abs(dy_detour) > 1.5f || blocking_obs != nullptr) {
            if (std::abs(dy_detour) > 1.5f) {
                my = (dy_detour > 0.0f) ? 1.0f : -1.0f;
            } else {
                my = 0.0f;
            }
            if (mx != 0.0f) {
                Vec3 probe_x = actor.pos;
                probe_x.x += mx * std::max(6.0f, speed * dt);
                if (map.circular_wrap) {
                    probe_x.x = wrap_x(probe_x.x, map.width);
                }
                if (undying::collides_any_obstacle(map,
                                                   FootprintBox{probe_x, actor.half_w, actor.half_d, actor.height})) {
                    // Dedicate full movement speed to sliding vertically clear of the obstacle face
                    mx = 0.0f;
                }
            }
        } else {
            // Reached bypass lane: hold steady Y while gliding past the obstacle
            my = 0.0f;
        }
    } else if (mx == 0.0f && my != 0.0f) {
        // 3. Pure vertical movement (e.g. bot aligning in depth): strafe past blocking obstacle
        Vec3 probe_y = actor.pos;
        probe_y.y = std::clamp(probe_y.y + my * std::max(8.0f, speed * depth_ratio * dt), map.road_y_min, map.road_y_max);
        if (const auto* vobs = undying::find_blocking_obstacle(
                map, FootprintBox{probe_y, actor.half_w, actor.half_d, actor.height})) {
            const float rel_x = rel_x_to(vobs->x);
            mx = (rel_x >= 0.0f) ? -1.0f : 1.0f;
            my = 0.0f;
        }
    }

    out_mx = mx;
    out_my = my;
}

float estimate_grenade_distance(float charge_ratio, const ProjectileDef& projectile) noexcept {
    const float c = std::clamp(charge_ratio, 0.0f, 1.0f);
    const float vx = projectile.throw_speed_x_min + c * (projectile.throw_speed_x_max - projectile.throw_speed_x_min);
    const float vz = projectile.throw_speed_z_min + c * (projectile.throw_speed_z_max - projectile.throw_speed_z_min);
    const float t = (vz + std::sqrt(vz * vz + 2.0f * kGravityZ * projectile.spawn_height_z)) / kGravityZ;
    return projectile.spawn_offset_x + vx * t;
}

float estimate_grenade_distance(float charge_ratio) noexcept {
    static const ProjectileDef kDefaultThrown{};
    return estimate_grenade_distance(charge_ratio, kDefaultThrown);
}

float solve_grenade_charge_for_distance(float target_abs_dx, const ProjectileDef& projectile) noexcept {
    float lo = 0.0f;
    float hi = 1.0f;
    for (int i = 0; i < 8; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (estimate_grenade_distance(mid, projectile) < target_abs_dx) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return 0.5f * (lo + hi);
}

float solve_grenade_charge_for_distance(float target_abs_dx) noexcept {
    static const ProjectileDef kDefaultThrown{};
    return solve_grenade_charge_for_distance(target_abs_dx, kDefaultThrown);
}

} // namespace undying::server::ai
