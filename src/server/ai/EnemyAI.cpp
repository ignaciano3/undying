#include "ai/EnemyAI.hpp"

#include "ai/Navigation.hpp"

#include <algorithm>
#include <cmath>

namespace undying::server::ai {

EnemyIntent HeuristicEnemyAI::decide(const SimWorldView& world, const SimActor& enemy, const EnemyDef& edef,
                                     ActorAIState& ai_state, float dt, float depth_ratio) {
    EnemyIntent intent;

    const SimActor* target = world.find_nearest_soldier(enemy, false);
    if (!target) {
        intent.action = EnemyActionKind::Idle;
        return intent;
    }

    const bool stunned = (enemy.smoke_stun_timer > 0.0f);
    const float walk_spd = edef.walk_speed * enemy.speed_mult * (stunned ? 0.65f : 1.0f);
    const float run_spd = stunned ? walk_spd : (edef.run_speed * enemy.speed_mult);

    const float dx = target->pos.x - enemy.pos.x;
    const float dy = target->pos.y - enemy.pos.y;
    const float abs_dx = std::abs(dx);
    const float abs_dy = std::abs(dy);
    const bool depth_aligned = enemy.footprint().aligned_in_depth(target->footprint());

    // 1. Witch passive / startled scream behavior
    if (edef.behavior_profile == "scream_summoner") {
        const float startle_r = enemy_param(edef, "startle_radius", 170.0f);
        float effective_special_cd = enemy.special_cooldown;
        if (!enemy.alerted) {
            if (abs_dx <= startle_r && abs_dy <= 95.0f) {
                intent.become_alerted = true;
                effective_special_cd = 0.0f;
            } else {
                intent.action = EnemyActionKind::Idle;
                return intent;
            }
        }
        if (effective_special_cd <= 0.0f) {
            intent.action = EnemyActionKind::WitchScream;
            return intent;
        }
    }

    // 2. Sight acquisition for non-Witch infected
    if (!enemy.alerted && !intent.become_alerted) {
        if (abs_dx <= edef.sight_radius) {
            intent.become_alerted = true;
        } else {
            const float offset = enemy.pos.x - ai_state.patrol_origin_x;
            bool patrol_right = enemy.facing_right;
            if (offset > 120.0f) patrol_right = false;
            if (offset < -120.0f) patrol_right = true;
            intent.action = EnemyActionKind::Patrol;
            intent.has_facing = true;
            intent.facing_right = patrol_right;
            return intent;
        }
    }

    intent.has_facing = true;
    intent.facing_right = (dx >= 0.0f);

    // 3. Jumper crouch telegraph -> parabolic leap (supports diagonal side-lane pounces)
    if (edef.behavior_profile == "leap_pinner") {
        if (enemy.telegraph_timer > 0.0f) {
            intent.action = EnemyActionKind::ContinueLeapTelegraph;
            intent.target_dx = dx;
            intent.target_dy = dy;
            return intent;
        }
        const float dist_2d = std::hypot(dx, dy);
        if (!stunned && enemy.special_cooldown <= 0.0f && dist_2d >= 75.0f && abs_dx <= edef.attack_range &&
            abs_dy <= 185.0f) {
            intent.action = EnemyActionKind::StartLeapTelegraph;
            intent.telegraph_duration = enemy_param(edef, "crouch_telegraph_sec", 0.40f);
            return intent;
        }
    }

    // 4. Spear frontal Protect guard & telegraphed lunge charge
    if (edef.behavior_profile == "frontal_guard_charger") {
        if (enemy.telegraph_timer > 0.0f) {
            intent.action = EnemyActionKind::ContinueChargeTelegraph;
            intent.guarding = true;
            return intent;
        }
        if (enemy.charge_timer > 0.0f) {
            intent.action = EnemyActionKind::ChargeStep;
            intent.guarding = false;
            intent.target_entity_id = target->entity_id;
            intent.target_depth_aligned = depth_aligned;
            intent.target_abs_dx = abs_dx;
            return intent;
        }
        if (!stunned && enemy.special_cooldown <= 0.0f && abs_dx >= 95.0f && abs_dx <= 210.0f && depth_aligned) {
            intent.action = EnemyActionKind::StartChargeTelegraph;
            intent.telegraph_duration = enemy_param(edef, "charge_telegraph_sec", 0.55f);
            intent.guarding = true;
            return intent;
        }
        // Hold frontal guard when advancing at mid-range
        intent.guarding = (abs_dx > edef.attack_range && abs_dx < 420.0f && depth_aligned);
    }

    // 5. Venom close spray & long-range arcing acid spit
    if (edef.behavior_profile == "corrosive_spitter") {
        const float spray_range = enemy_param(edef, "spray_range", 140.0f);
        if (abs_dx <= spray_range && depth_aligned) {
            intent.action = EnemyActionKind::VenomSpray;
            return intent;
        }
        if (!stunned && enemy.special_cooldown <= 0.0f && abs_dx > spray_range && abs_dx <= edef.attack_range) {
            intent.action = EnemyActionKind::VenomSpit;
            intent.target_dx = dx;
            intent.target_dy = dy;
            return intent;
        }
    }

    // 6. Standard melee attack when in footprint edge-to-edge reach & depth contact
    const bool uses_ranged_attack_range =
        (edef.behavior_profile == "leap_pinner" || edef.behavior_profile == "corrosive_spitter");
    const float reach_bonus = uses_ranged_attack_range ? 26.0f : std::max(18.0f, edef.attack_range * 0.55f);
    const float melee_reach = enemy.half_w + target->half_w + reach_bonus;
    const bool melee_depth_ok = depth_aligned || (abs_dy <= (enemy.half_d + target->half_d + 8.0f));
    if (abs_dx <= melee_reach && melee_depth_ok) {
        intent.action = EnemyActionKind::MeleeAttack;
        intent.guarding = false;
        intent.target_entity_id = target->entity_id;
        return intent;
    }

    // 7. Chase target along X & depth Y with role-specific off-lane flanking & obstacle steering
    const float move_spd = (intent.guarding || stunned) ? walk_spd : run_spd;
    float chase_dx = (abs_dx > melee_reach * 0.65f) ? dx : 0.0f;
    float desired_y = target->pos.y;

    if (edef.behavior_profile == "leap_pinner") {
        if (abs_dx <= 95.0f && enemy.special_cooldown > 1.5f) {
            desired_y = target->pos.y;
            chase_dx = (abs_dx > 42.0f) ? dx : 0.0f;
        } else {
            desired_y = pick_offlane_y(world.map, target->pos.y, ai_state.flank_y_offset);
            if (enemy.special_cooldown > 0.0f && abs_dx < 150.0f) {
                chase_dx = 0.0f;
            }
        }
    } else if (edef.behavior_profile == "corrosive_spitter") {
        const float spray_range = enemy_param(edef, "spray_range", 140.0f);
        if (abs_dx > spray_range) {
            desired_y = pick_offlane_y(world.map, target->pos.y, ai_state.flank_y_offset);
            if (abs_dx <= 360.0f && abs_dx >= 210.0f) {
                chase_dx = 0.0f;
            } else if (abs_dx < 210.0f && enemy.special_cooldown > 0.0f) {
                chase_dx = -dx * 0.5f;
            }
        }
    } else if (edef.behavior_profile == "scream_summoner") {
        if (abs_dx > 130.0f) {
            const float offlane_y = pick_offlane_y(world.map, target->pos.y, ai_state.flank_y_offset);
            const float flank_weight = std::clamp((abs_dx - 110.0f) / 110.0f, 0.0f, 1.0f);
            desired_y = target->pos.y + (offlane_y - target->pos.y) * flank_weight;
        }
    } else if (edef.behavior_profile == "frontal_guard_charger") {
        if (abs_dx > 260.0f) {
            const float flank_weight = std::clamp((abs_dx - 260.0f) / 140.0f, 0.0f, 1.0f);
            desired_y = std::clamp(target->pos.y + ai_state.flank_y_offset * flank_weight, world.map.road_y_min,
                                   world.map.road_y_max);
        }
    } else {
        const float flank_weight = std::clamp((abs_dx - 95.0f) / 140.0f, 0.0f, 1.0f);
        desired_y = std::clamp(target->pos.y + ai_state.flank_y_offset * flank_weight, world.map.road_y_min,
                               world.map.road_y_max);
    }

    const float dy_desired = desired_y - enemy.pos.y;
    const float chase_dy = (std::abs(dy_desired) > 6.0f) ? dy_desired : 0.0f;
    float steer_mx = 0.0f;
    float steer_my = 0.0f;
    compute_steering(world.map, enemy, ai_state, chase_dx, chase_dy, move_spd, dt, depth_ratio, steer_mx, steer_my);

    intent.action = EnemyActionKind::Move;
    intent.move_x = steer_mx;
    intent.move_y = steer_my;
    intent.use_run_speed = !(intent.guarding || stunned);
    return intent;
}

} // namespace undying::server::ai
