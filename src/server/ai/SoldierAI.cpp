#include "ai/SoldierAI.hpp"

#include "ai/Navigation.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace undying::server::ai {

bool HeuristicSoldierAI::try_smoke_for_revive(const SimWorldView& world, const SimActor& bot,
                                              const SimActor& downed_ally, ActorAIState& ai_state,
                                              SoldierIntent& intent) const {
    if (bot.downed || bot.pinned_by_entity_id != 0 || bot.smoke_grenades <= 0 || bot.skill_cooldown > 0.0f ||
        ai_state.bot_ability_cooldown > 0.0f || bot.action_lock_timer > 0.0f) {
        return false;
    }

    for (const auto& h : world.hazards) {
        if (h.kind != net::NetHazardKind::SmokeCloud) continue;
        if (std::abs(delta_x(world.map, h.x, downed_ally.pos.x)) <= 160.0f &&
            std::abs(h.y - downed_ally.pos.y) <= 70.0f) {
            return false;
        }
    }

    int nearby_enemies = 0;
    for (const auto& e : world.actors) {
        if (e.kind != net::NetEntityKind::Enemy || !e.alive || e.smoke_stun_timer > 0.0f) continue;
        const float edx = delta_x(world.map, downed_ally.pos.x, e.pos.x);
        const float edy = e.pos.y - downed_ally.pos.y;
        if (std::hypot(edx, edy) <= 260.0f) {
            ++nearby_enemies;
        }
    }
    if (nearby_enemies < 2) {
        return false;
    }

    const float dx = delta_x(world.map, bot.pos.x, downed_ally.pos.x);
    const float dy = downed_ally.pos.y - bot.pos.y;
    const float abs_dx = std::abs(dx);
    if (std::abs(dy) > 55.0f || abs_dx < 160.0f || abs_dx > 460.0f) {
        return false;
    }

    intent.has_facing = true;
    intent.facing_right = (dx >= 0.0f);
    intent.use_ability = true;
    intent.has_smoke_selection = true;
    intent.select_smoke = true;
    intent.throw_charge = solve_grenade_charge_for_distance(
        abs_dx, projectile_def_for(world.registry, net::NetProjectileKind::SmokeGrenade));
    ai_state.bot_ability_cooldown = 10.0f;
    return true;
}

bool HeuristicSoldierAI::try_use_ability(const SimWorldView& world, const SimActor& bot,
                                         const SimActor* primary_target, ActorAIState& ai_state,
                                         SoldierIntent& intent) const {
    if (bot.downed || bot.pinned_by_entity_id != 0 || bot.skill_cooldown > 0.0f ||
        ai_state.bot_ability_cooldown > 0.0f || bot.action_lock_timer > 0.0f) {
        return false;
    }
    const SoldierDef* sdef = world.registry.find_soldier(bot.def_id);
    if (!sdef) return false;

    if (sdef->signature_skill_id == "airstrike") {
        const auto& pdef = projectile_def_for(world.registry, net::NetProjectileKind::AirstrikeBomb);
        struct DropZone {
            float x = 0.0f;
            float y = 0.0f;
        };
        std::vector<DropZone> zones;
        zones.reserve(static_cast<std::size_t>(std::max(0, pdef.airstrike_count)));
        for (int i = 0; i < pdef.airstrike_count; ++i) {
            const float drop_x = std::clamp(
                bot.pos.x + pdef.airstrike_start_offset_x + static_cast<float>(i) * pdef.airstrike_spacing_x,
                pdef.airstrike_map_margin, world.map.width - pdef.airstrike_map_margin);
            if (std::abs(drop_x - bot.pos.x) < pdef.airstrike_safe_radius_x) continue;
            const float drop_y = world.map.road_y_min +
                                 (world.map.road_y_max - world.map.road_y_min) *
                                     (0.2f + 0.65f * static_cast<float>((i * 41) % 100) / 100.0f);
            zones.push_back({drop_x, drop_y});
        }
        if (zones.empty()) return false;

        // Friendly-fire safety: never call airstrike if any alive soldier is in a bomb's padded blast zone
        for (const auto& s : world.actors) {
            if (s.kind != net::NetEntityKind::Soldier || !s.alive) continue;
            for (const auto& z : zones) {
                if (s.footprint().within_elliptical_aoe(
                        z.x, z.y, pdef.blast_radius_x + pdef.ai_safe_margin_x,
                        pdef.blast_radius_y + pdef.ai_safe_margin_y)) {
                    return false;
                }
            }
        }

        int hit_enemies = 0;
        for (const auto& e : world.actors) {
            if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
            for (const auto& z : zones) {
                if (e.footprint().within_elliptical_aoe(z.x, z.y, pdef.blast_radius_x, pdef.blast_radius_y)) {
                    ++hit_enemies;
                    break;
                }
            }
        }
        if (hit_enemies > 12) {
            intent.use_ability = true;
            intent.throw_charge = 0.5f;
            ai_state.bot_ability_cooldown = 14.0f;
            return true;
        }
        return false;
    }

    if (sdef->signature_skill_id == "grenade_kit") {
        const auto& frag_def = projectile_def_for(world.registry, net::NetProjectileKind::FragGrenade);
        const auto& smoke_def = projectile_def_for(world.registry, net::NetProjectileKind::SmokeGrenade);
        auto eval_cluster = [&](const SimActor& anchor, float rx, float ry, bool ignore_stunned,
                                const ProjectileDef& projectile, float& out_charge, float& out_dx,
                                int& out_count, bool& out_special) {
            const float dx = delta_x(world.map, bot.pos.x, anchor.pos.x);
            const float abs_dx = std::abs(dx);
            const float dy = std::abs(anchor.pos.y - bot.pos.y);
            if (abs_dx < 185.0f || abs_dx > 650.0f || dy > std::min(ry, 85.0f)) {
                out_count = 0;
                return false;
            }
            const float charge = solve_grenade_charge_for_distance(abs_dx, projectile);
            const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
            float land_x = bot.pos.x + dir * estimate_grenade_distance(charge, projectile);
            if (world.map.circular_wrap) {
                land_x = wrap_x(land_x, world.map.width);
            }
            const float land_y = bot.pos.y;

            int count = 0;
            bool special = false;
            for (const auto& e : world.actors) {
                if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
                if (ignore_stunned && e.smoke_stun_timer > 0.0f) continue;
                const float ex = bot.pos.x + delta_x(world.map, bot.pos.x, e.pos.x);
                const float local_land_x = bot.pos.x + delta_x(world.map, bot.pos.x, land_x);
                const float ndx = (ex - local_land_x) / rx;
                const float ndy = (e.pos.y - land_y) / ry;
                if (ndx * ndx + ndy * ndy <= 1.0f) {
                    ++count;
                    const EnemyDef* edef = world.registry.find_enemy(e.def_id);
                    if (edef && edef->is_special()) {
                        special = true;
                    }
                }
            }
            out_charge = charge;
            out_dx = dx;
            out_count = count;
            out_special = special;
            return true;
        };

        // 1. Offensive Frag Grenade on enemy clusters (with friendly-fire check)
        if (bot.frag_grenades > 0) {
            float best_charge = 0.0f;
            float best_dx = 0.0f;
            int best_score = 0;

            auto try_frag_anchor = [&](const SimActor& anchor) {
                float charge = 0.0f;
                float dx = 0.0f;
                int count = 0;
                bool special = false;
                if (!eval_cluster(anchor, frag_def.blast_radius_x, frag_def.blast_radius_y, false, frag_def,
                                  charge, dx, count, special)) return;
                if (count <= 5) return;

                const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
                const float local_land_x = bot.pos.x + dir * estimate_grenade_distance(charge, frag_def);
                const float safe_rx = frag_def.blast_radius_x + frag_def.ai_safe_margin_x;
                const float safe_ry = frag_def.blast_radius_y + frag_def.ai_safe_margin_y;
                for (const auto& s : world.actors) {
                    if (s.kind != net::NetEntityKind::Soldier || !s.alive) continue;
                    const float sx = bot.pos.x + delta_x(world.map, bot.pos.x, s.pos.x);
                    const float ndx = (sx - local_land_x) / safe_rx;
                    const float ndy = (s.pos.y - bot.pos.y) / safe_ry;
                    if (ndx * ndx + ndy * ndy <= 1.0f) {
                        return; // Abort if any teammate is near blast radius
                    }
                }

                const int score = count + (special ? 2 : 0);
                if (score > best_score) {
                    best_score = score;
                    best_charge = charge;
                    best_dx = dx;
                }
            };

            if (primary_target && primary_target->alive) {
                try_frag_anchor(*primary_target);
            }
            if (best_score == 0) {
                for (const auto& e : world.actors) {
                    if (e.kind == net::NetEntityKind::Enemy && e.alive) {
                        try_frag_anchor(e);
                    }
                }
            }

            if (best_score > 0) {
                intent.has_facing = true;
                intent.facing_right = (best_dx >= 0.0f);
                intent.use_ability = true;
                intent.has_smoke_selection = true;
                intent.select_smoke = false;
                intent.throw_charge = best_charge;
                ai_state.bot_ability_cooldown = 9.0f;
                return true;
            }
        }

        // 2. Defensive Smoke Grenade on dense approaching clusters (zero friendly fire)
        if (bot.smoke_grenades > 0) {
            for (const auto& e : world.actors) {
                if (e.kind != net::NetEntityKind::Enemy || !e.alive || e.smoke_stun_timer > 0.0f) continue;
                const float abs_dx = std::abs(delta_x(world.map, bot.pos.x, e.pos.x));
                if (abs_dx > 450.0f) continue;
                float charge = 0.0f;
                float dx = 0.0f;
                int count = 0;
                bool special = false;
                if (!eval_cluster(e, smoke_def.blast_radius_x, smoke_def.blast_radius_y, true, smoke_def,
                                  charge, dx, count, special)) continue;
                if (count < 3) continue;

                const float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
                float land_x = bot.pos.x + dir * estimate_grenade_distance(charge, smoke_def);
                if (world.map.circular_wrap) {
                    land_x = wrap_x(land_x, world.map.width);
                }
                bool already_smoked = false;
                for (const auto& h : world.hazards) {
                    if (h.kind == net::NetHazardKind::SmokeCloud &&
                        std::abs(delta_x(world.map, h.x, land_x)) <= 160.0f &&
                        std::abs(h.y - bot.pos.y) <= 70.0f) {
                        already_smoked = true;
                        break;
                    }
                }
                if (already_smoked) continue;

                intent.has_facing = true;
                intent.facing_right = (dx >= 0.0f);
                intent.use_ability = true;
                intent.has_smoke_selection = true;
                intent.select_smoke = true;
                intent.throw_charge = charge;
                ai_state.bot_ability_cooldown = 10.0f;
                return true;
            }
        }
    }

    return false;
}

SoldierIntent HeuristicSoldierAI::decide(const SimWorldView& world, const SimActor& bot, ActorAIState& ai_state,
                                           float dt, float depth_ratio) {
    SoldierIntent intent;
    ai_state.bot_ability_cooldown = std::max(0.0f, ai_state.bot_ability_cooldown - dt);

    // 1. Find leader: host's soldier if alive, else nearest alive human soldier
    const SimActor* leader = nullptr;
    float best_leader_d2 = 1e18f;
    for (const auto& a : world.actors) {
        if (a.kind != net::NetEntityKind::Soldier || !a.alive || a.is_bot) continue;
        if (a.owner_player_id == world.host_player_id) {
            leader = &a;
            break;
        }
        const float dx = delta_x(world.map, bot.pos.x, a.pos.x);
        const float dy = a.pos.y - bot.pos.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_leader_d2) {
            best_leader_d2 = d2;
            leader = &a;
        }
    }

    if (!leader) {
        return intent;
    }

    if (bot.pinned_by_entity_id != 0) {
        return intent;
    }

    // 2. Compute 0-based index among living bots for clean formation fan-out
    int bot_index = 0;
    for (const auto& a : world.actors) {
        if (&a == &bot) break;
        if (a.kind == net::NetEntityKind::Soldier && a.is_bot && a.alive) {
            ++bot_index;
        }
    }

    const float facing_dir = leader->facing_right ? 1.0f : -1.0f;
    float follow_x = leader->pos.x - facing_dir * (90.0f + 60.0f * static_cast<float>(bot_index));
    if (world.map.circular_wrap) {
        follow_x = wrap_x(follow_x, world.map.width);
    } else {
        follow_x = std::clamp(follow_x, 64.0f, std::max(64.0f, world.map.width - 64.0f));
    }
    float follow_y = std::clamp(leader->pos.y + ((bot_index % 2 == 0) ? -30.0f : 30.0f), world.map.road_y_min,
                                world.map.road_y_max);
    if (collides_any_obstacle(world.map, FootprintBox{Vec3{follow_x, follow_y, 0.0f}, bot.half_w, bot.half_d, bot.height})) {
        const Vec3 clear_follow =
            find_clear_spawn(world.map, Vec3{follow_x, follow_y, 0.0f}, bot.half_w, bot.half_d, bot.height);
        follow_x = clear_follow.x;
        follow_y = clear_follow.y;
    }

    const float dx_leader = delta_x(world.map, bot.pos.x, leader->pos.x);
    const float dy_leader = leader->pos.y - bot.pos.y;
    const float dist_to_leader = std::hypot(dx_leader, dy_leader);

    // 3. Threat detection (retarget ~every 0.25s or when target is missing/dead/out of range)
    const WeaponDef* wdef = world.active_weapon_for(bot);
    const float max_engage_x = wdef ? std::min(wdef->max_range, 520.0f) : 400.0f;

    ai_state.bot_think_timer -= dt;
    const SimActor* target = (ai_state.bot_target_id != 0) ? world.find_actor_by_id(ai_state.bot_target_id) : nullptr;
    if (target && (target->kind != net::NetEntityKind::Enemy || !target->alive ||
                   std::abs(delta_x(world.map, bot.pos.x, target->pos.x)) > max_engage_x ||
                   std::abs(target->pos.y - bot.pos.y) > 120.0f)) {
        target = nullptr;
        ai_state.bot_target_id = 0;
    }

    if (!target || ai_state.bot_think_timer <= 0.0f) {
        ai_state.bot_think_timer = 0.25f;
        const SimActor* best = nullptr;
        float best_dist_sq = 1e18f;
        for (const auto& e : world.actors) {
            if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
            const float edx = delta_x(world.map, bot.pos.x, e.pos.x);
            const float edy = e.pos.y - bot.pos.y;
            if (std::abs(edx) <= max_engage_x && std::abs(edy) <= 120.0f) {
                const float d2 = edx * edx + edy * edy;
                if (d2 < best_dist_sq) {
                    best_dist_sq = d2;
                    best = &e;
                }
            }
        }
        target = best;
        ai_state.bot_target_id = target ? target->entity_id : 0;
    }

    // 4. Downed Last Stand: shoot aligned threat with sidearm, no movement
    if (bot.downed) {
        if (target) {
            const float dx_enemy = delta_x(world.map, bot.pos.x, target->pos.x);
            intent.has_facing = true;
            intent.facing_right = (dx_enemy >= 0.0f);
            const bool aligned = bot.footprint().aligned_in_depth(target->footprint()) ||
                                 bot.footprint().aligned_for_headshot(target->footprint());
            intent.shoot = aligned;
        }
        return intent;
    }

    const float dx_follow = delta_x(world.map, bot.pos.x, follow_x);
    const float dy_follow = follow_y - bot.pos.y;

    const float walk_spd = bot.stats.evaluate(StatId::WalkSpeed);
    const float sprint_spd = bot.stats.evaluate(StatId::SprintSpeed);

    // Self-heal when carrying medical supplies and injured or near permanent death
    if (bot.consumable == net::NetConsumableKind::Medkit &&
        (bot.health < bot.max_health * 0.45f || (bot.downs_count >= 2 && bot.health < bot.max_health))) {
        intent.heal_self = true;
    } else if (bot.consumable == net::NetConsumableKind::PainPills &&
               (bot.health + bot.temp_health < bot.max_health * 0.55f)) {
        intent.heal_self = true;
    }

    // Priority 1: Rescue any pinned teammate (human first, then nearest)
    const SimActor* pinner = nullptr;
    float best_pin_score = 1e18f;
    for (const auto& ally : world.actors) {
        if (ally.kind != net::NetEntityKind::Soldier || !ally.alive || ally.entity_id == bot.entity_id) continue;
        if (ally.pinned_by_entity_id == 0) continue;
        const SimActor* candidate_pinner = world.find_actor_by_id(ally.pinned_by_entity_id);
        if (!candidate_pinner || !candidate_pinner->alive) continue;
        const float d =
            std::hypot(delta_x(world.map, bot.pos.x, candidate_pinner->pos.x), candidate_pinner->pos.y - bot.pos.y);
        const float score = d - (ally.is_bot ? 0.0f : 5000.0f);
        if (score < best_pin_score) {
            best_pin_score = score;
            pinner = candidate_pinner;
        }
    }
    const bool rescuing_pin = (pinner != nullptr);
    if (rescuing_pin) {
        target = pinner;
        ai_state.bot_target_id = pinner->entity_id;
        const float dx_pin = delta_x(world.map, bot.pos.x, pinner->pos.x);
        const float dy_pin = pinner->pos.y - bot.pos.y;
        intent.has_facing = true;
        intent.facing_right = (dx_pin >= 0.0f);
        if (std::abs(dx_pin) <= 135.0f && std::abs(dy_pin) <= 48.0f && bot.shove_cooldown <= 0.0f) {
            intent.shove = true;
            intent.has_shove_facing = true;
            intent.shove_facing_right = (dx_pin >= 0.0f);
            return intent;
        }
        if (std::abs(dx_pin) > max_engage_x) {
            compute_steering(world.map, bot, ai_state, dx_pin, dy_pin, sprint_spd, dt, depth_ratio, intent.move_x,
                             intent.move_y);
            intent.sprint = true;
            return intent;
        }
    }

    // Priority 2: Revive downed teammate (only the closest upright unpinned bot responds)
    if (!rescuing_pin) {
        const SimActor* revive_ally = nullptr;
        float best_revive_score = 1e18f;
        for (const auto& ally : world.actors) {
            if (ally.kind != net::NetEntityKind::Soldier || !ally.alive || !ally.downed ||
                ally.entity_id == bot.entity_id) {
                continue;
            }
            if (ally.being_revived_this_tick) continue;

            const float my_dist = std::hypot(delta_x(world.map, bot.pos.x, ally.pos.x), ally.pos.y - bot.pos.y);
            bool another_bot_closer = false;
            for (const auto& other : world.actors) {
                if (other.kind != net::NetEntityKind::Soldier || !other.is_bot || !other.alive || other.downed ||
                    other.pinned_by_entity_id != 0 || other.entity_id == bot.entity_id) {
                    continue;
                }
                const float other_dist =
                    std::hypot(delta_x(world.map, other.pos.x, ally.pos.x), ally.pos.y - other.pos.y);
                if (other_dist + 1.0f < my_dist ||
                    (std::abs(other_dist - my_dist) <= 1.0f && other.entity_id < bot.entity_id)) {
                    another_bot_closer = true;
                    break;
                }
            }
            if (another_bot_closer) continue;

            const float urgency = ally.bleedout_timer - (ally.is_bot ? 0.0f : 100.0f);
            if (urgency < best_revive_score) {
                best_revive_score = urgency;
                revive_ally = &ally;
            }
        }

        if (revive_ally) {
            if (try_smoke_for_revive(world, bot, *revive_ally, ai_state, intent)) {
                return intent;
            }

            // Shove away enemies crowding the rescuer before channeling
            if (bot.shove_cooldown <= 0.0f) {
                for (const auto& e : world.actors) {
                    if (e.kind != net::NetEntityKind::Enemy || !e.alive) continue;
                    const float edx = delta_x(world.map, bot.pos.x, e.pos.x);
                    const float edy = std::abs(e.pos.y - bot.pos.y);
                    if (std::abs(edx) < 85.0f && edy < 42.0f) {
                        intent.shove = true;
                        intent.has_shove_facing = true;
                        intent.shove_facing_right = (edx >= 0.0f);
                        break;
                    }
                }
            }

            const float dx_ally = delta_x(world.map, bot.pos.x, revive_ally->pos.x);
            const float dy_ally = revive_ally->pos.y - bot.pos.y;
            if (std::abs(dx_ally) <= 82.0f && std::abs(dy_ally) <= 38.0f) {
                intent.track_stuck = false;
                intent.has_facing = true;
                intent.facing_right = (dx_ally >= 0.0f);
                intent.interact = true;
                return intent;
            }

            compute_steering(world.map, bot, ai_state, (std::abs(dx_ally) > 12.0f) ? dx_ally : 0.0f,
                             (std::abs(dy_ally) > 12.0f) ? dy_ally : 0.0f, sprint_spd, dt, depth_ratio, intent.move_x,
                             intent.move_y);
            intent.sprint = true;
            intent.track_stuck = true;
            intent.allow_stuck_teleport = true;
            intent.stuck_teleport_dest = Vec3{revive_ally->pos.x, revive_ally->pos.y, 0.0f};
            return intent;
        }
    }

    // 5. Rejoin leader if far behind (with obstacle steering + stuck failsafe)
    if (!rescuing_pin && dist_to_leader > 450.0f) {
        compute_steering(world.map, bot, ai_state, (std::abs(dx_follow) > 12.0f) ? dx_follow : 0.0f,
                         (std::abs(dy_follow) > 12.0f) ? dy_follow : 0.0f, sprint_spd, dt, depth_ratio, intent.move_x,
                         intent.move_y);
        intent.sprint = true;
        intent.track_stuck = true;
        intent.allow_stuck_teleport = true;
        intent.stuck_teleport_dest = Vec3{follow_x, follow_y, 0.0f};
        return intent;
    }

    // 6. Engage nearby threat (and trigger tactical abilities when advantageous)
    if (target) {
        intent.track_stuck = false;
        if (!rescuing_pin && try_use_ability(world, bot, target, ai_state, intent)) {
            return intent;
        }
        const float dx_enemy = delta_x(world.map, bot.pos.x, target->pos.x);
        const float dy_enemy = target->pos.y - bot.pos.y;
        intent.has_facing = true;
        intent.facing_right = (dx_enemy >= 0.0f);
        intent.lock_facing_after_move = true;

        if (std::abs(dx_enemy) < 55.0f && bot.shove_cooldown <= 0.0f) {
            intent.shove = true;
            intent.has_shove_facing = true;
            intent.shove_facing_right = (dx_enemy >= 0.0f);
        }

        const bool aligned = bot.footprint().aligned_in_depth(target->footprint()) ||
                             bot.footprint().aligned_for_headshot(target->footprint());
        if (aligned) {
            intent.shoot = true;
        } else {
            compute_steering(world.map, bot, ai_state, 0.0f, dy_enemy, walk_spd, dt, depth_ratio, intent.move_x,
                             intent.move_y);
        }
        return intent;
    }

    // Check tactical abilities (e.g. P90 airstrike / long-range frag) even when no close target is in primary range
    if (try_use_ability(world, bot, nullptr, ai_state, intent)) {
        return intent;
    }

    // 7. Maintain formation around follow point (with obstacle steering)
    if (std::abs(dx_follow) > 40.0f || std::abs(dy_follow) > 20.0f) {
        const bool sprint = (std::abs(dx_follow) > 300.0f);
        compute_steering(world.map, bot, ai_state, (std::abs(dx_follow) > 40.0f) ? dx_follow : 0.0f,
                         (std::abs(dy_follow) > 20.0f) ? dy_follow : 0.0f, sprint ? sprint_spd : walk_spd, dt,
                         depth_ratio, intent.move_x, intent.move_y);
        intent.sprint = sprint;
        intent.track_stuck = true;
        intent.allow_stuck_teleport = false;
    } else {
        intent.track_stuck = false;
    }

    return intent;
}

} // namespace undying::server::ai
