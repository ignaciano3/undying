#include "net/DefeatCinematic.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace undying::client {

namespace {

constexpr float kCinematicGravityZ = 980.0f;
constexpr float kMinMapMarginX = 48.0f;
constexpr float kRoadTopMargin = 8.0f;
constexpr float kRoadBottomMargin = 12.0f;
constexpr float kWanderEdgeX = 64.0f;
constexpr float kWanderTopMargin = 12.0f;
constexpr float kWanderBottomMargin = 16.0f;

} // namespace

void DefeatCinematic::reset() noexcept {
    map_ = MapDef{};
    active_ = false;
    elapsed_sec_ = 0.0f;
    has_focal_point_ = false;
    focal_point_ = Vec3{};
    rng_state_ = 0xD3ADFE57u;
    enemies_.clear();
    index_by_id_.clear();
}

std::uint32_t DefeatCinematic::next_u32() noexcept {
    rng_state_ = rng_state_ * 1664525u + 1013904223u;
    return rng_state_;
}

float DefeatCinematic::next_unit() noexcept {
    return static_cast<float>((next_u32() >> 8) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float DefeatCinematic::next_range(float min_val, float max_val) noexcept {
    return min_val + (max_val - min_val) * next_unit();
}

void DefeatCinematic::enter_eating(DefeatEnemyState& e) noexcept {
    e.role = CinematicEnemyRole::Eating;
    e.approach_stuck_timer = 0.0f;
    const float cdx = map_delta_x(map_, e.pos.x, e.corpse_pos.x);
    if (std::abs(cdx) > 1.0f) {
        e.facing_right = (cdx >= 0.0f);
    }
    if (e.has_dedicated_eat_clip) {
        e.anim = CinematicAnimKind::Eat;
        e.anim_fps = next_range(7.2f, 9.2f);
        e.eat_swing_active = true;
        e.state_timer = 0.0f;
    } else {
        // Stagger initial swing vs pause so non-dedicated specials don't swing in unison
        e.eat_swing_active = (next_unit() < 0.65f);
        if (e.eat_swing_active) {
            e.anim = CinematicAnimKind::Eat;
            e.anim_fps = 8.0f;
            e.state_timer = next_range(0.75f, 1.05f);
        } else {
            e.anim = CinematicAnimKind::EatPauseIdle;
            e.anim_fps = 6.5f;
            e.state_timer = next_range(1.1f, 2.2f);
        }
    }
}

void DefeatCinematic::enter_wander(DefeatEnemyState& e) noexcept {
    e.role = CinematicEnemyRole::Wander;
    e.anim = CinematicAnimKind::Walk;
    const float speed = std::clamp(e.walk_speed * next_range(0.38f, 0.62f), 26.0f, 65.0f);
    const bool go_right = (next_u32() & 1u) != 0;
    const float dir_x = go_right ? 1.0f : -1.0f;
    const float y_ratio = next_range(-0.42f, 0.42f);
    const float len = std::hypot(dir_x, y_ratio);
    e.wander_vx = (dir_x / len) * speed;
    e.wander_vy = (y_ratio / len) * speed;
    e.facing_right = go_right;
    e.anim_fps = std::clamp(6.0f + speed * 0.045f, 6.5f, 9.0f);
    e.state_timer = next_range(2.0f, 5.2f);
}

void DefeatCinematic::enter_stay_still(DefeatEnemyState& e) noexcept {
    e.role = CinematicEnemyRole::StayStill;
    e.anim = CinematicAnimKind::Idle;
    e.wander_vx = 0.0f;
    e.wander_vy = 0.0f;
    e.anim_fps = next_range(6.0f, 7.6f);
    e.state_timer = next_range(1.6f, 4.4f);
}

bool DefeatCinematic::try_move(DefeatEnemyState& e, float dx, float dy) const noexcept {
    bool moved = false;
    const float min_y = map_.road_y_min + kRoadTopMargin;
    const float max_y = std::max(min_y, map_.road_y_max - kRoadBottomMargin);

    if (std::abs(dx) > 0.0001f) {
        Vec3 cand = e.pos;
        cand.x += dx;
        if (map_.circular_wrap) {
            cand.x = wrap_x(cand.x, map_.width);
        } else {
            const float max_x = std::max(kMinMapMarginX, map_.width - kMinMapMarginX);
            cand.x = std::clamp(cand.x, kMinMapMarginX, max_x);
        }
        if (std::abs(cand.x - e.pos.x) > 0.0001f &&
            !collides_any_obstacle(map_, FootprintBox{cand, e.half_w, e.half_d, e.height})) {
            e.pos.x = cand.x;
            moved = true;
        }
    }

    if (std::abs(dy) > 0.0001f) {
        Vec3 cand = e.pos;
        cand.y = std::clamp(cand.y + dy, min_y, max_y);
        if (std::abs(cand.y - e.pos.y) > 0.0001f &&
            !collides_any_obstacle(map_, FootprintBox{cand, e.half_w, e.half_d, e.height})) {
            e.pos.y = cand.y;
            moved = true;
        }
    }

    return moved;
}

void DefeatCinematic::begin(const MapDef& map, std::uint32_t seed, const std::vector<DefeatCorpseInput>& corpses,
                            const std::vector<DefeatEnemyInput>& living_enemies) {
    reset();
    map_ = map;
    active_ = true;
    rng_state_ = (seed != 0 ? seed : 0xD3ADFE57u) ^ 0x9E3779B9u;

    const float road_min_y = map_.road_y_min + kRoadTopMargin;
    const float road_max_y = std::max(road_min_y, map_.road_y_max - kRoadBottomMargin);

    // Choose focal corpse: prefer local player, then any human, then first corpse.
    std::vector<DefeatCorpseInput> ordered_corpses = corpses;
    if (!ordered_corpses.empty()) {
        std::size_t focal_idx = 0;
        bool found_local = false;
        bool found_human = false;
        for (std::size_t i = 0; i < ordered_corpses.size(); ++i) {
            if (ordered_corpses[i].is_local_player) {
                focal_idx = i;
                found_local = true;
                break;
            }
            if (!found_human && ordered_corpses[i].is_human) {
                focal_idx = i;
                found_human = true;
            }
        }
        (void)found_local;
        if (focal_idx != 0) {
            std::swap(ordered_corpses[0], ordered_corpses[focal_idx]);
        }
        focal_point_ = ordered_corpses[0].pos;
        focal_point_.y = std::clamp(focal_point_.y, road_min_y, road_max_y);
        focal_point_.z = 0.0f;
        has_focal_point_ = true;
    }

    // Sort living enemies by entity_id so RNG consumption and assignments are strictly deterministic.
    std::vector<DefeatEnemyInput> sorted_enemies = living_enemies;
    std::sort(sorted_enemies.begin(), sorted_enemies.end(),
              [](const DefeatEnemyInput& a, const DefeatEnemyInput& b) { return a.entity_id < b.entity_id; });

    enemies_.reserve(sorted_enemies.size());
    index_by_id_.reserve(sorted_enemies.size());
    for (const auto& inp : sorted_enemies) {
        DefeatEnemyState st;
        st.entity_id = inp.entity_id;
        st.half_w = inp.half_w;
        st.half_d = inp.half_d;
        st.height = inp.height;
        st.walk_speed = inp.walk_speed;
        st.has_dedicated_eat_clip = inp.has_dedicated_eat_clip;
        st.prefers_still = inp.prefers_still;
        st.pos = inp.pos;
        st.vel_z = inp.vel_z;
        st.facing_right = inp.facing_right;
        st.anim_phase = next_unit();
        index_by_id_.emplace(st.entity_id, enemies_.size());
        enemies_.push_back(st);
    }

    std::vector<bool> assigned(enemies_.size(), false);
    constexpr std::array<Vec3, kMaxFeastersPerCorpse> kSlotOffsets{{
        {-48.0f, 8.0f, 0.0f},
        {48.0f, 10.0f, 0.0f},
        {-28.0f, -10.0f, 0.0f},
        {30.0f, -12.0f, 0.0f},
    }};

    for (const auto& corpse_raw : ordered_corpses) {
        Vec3 corpse_pos = corpse_raw.pos;
        corpse_pos.y = std::clamp(corpse_pos.y, road_min_y, road_max_y);
        corpse_pos.z = 0.0f;

        struct Candidate {
            std::size_t idx = 0;
            std::uint32_t entity_id = 0;
            float score = 0.0f;
        };

        auto collect_candidates = [&](float max_radius) {
            std::vector<Candidate> cands;
            for (std::size_t i = 0; i < enemies_.size(); ++i) {
                if (assigned[i]) continue;
                const auto& e = enemies_[i];
                const float dx = map_delta_x(map_, e.pos.x, corpse_pos.x);
                const float dy = corpse_pos.y - e.pos.y;
                const float dist = std::hypot(dx, dy * 1.8f);
                if (dist <= max_radius) {
                    const float score = dist - (e.has_dedicated_eat_clip ? 45.0f : 0.0f);
                    cands.push_back({i, e.entity_id, score});
                }
            }
            std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
                if (std::abs(a.score - b.score) > 0.001f) {
                    return a.score < b.score;
                }
                return a.entity_id < b.entity_id;
            });
            return cands;
        };

        std::vector<Candidate> chosen = collect_candidates(kFeastEngageRadius);
        std::size_t max_take = kMaxFeastersPerCorpse;
        if (chosen.empty()) {
            chosen = collect_candidates(kFallbackFeastRadius);
            max_take = kFallbackMaxFeasters;
        }
        if (chosen.size() > max_take) {
            chosen.resize(max_take);
        }

        std::array<bool, kMaxFeastersPerCorpse> slot_used{};
        for (const auto& cand : chosen) {
            auto& e = enemies_[cand.idx];
            assigned[cand.idx] = true;

            // Match each feaster to the closest unused surround slot so left/right zombies don't cross over
            std::size_t best_slot = 0;
            float best_slot_dist = 1e18f;
            Vec3 best_slot_pos{};
            for (std::size_t s = 0; s < kSlotOffsets.size(); ++s) {
                if (slot_used[s]) continue;
                Vec3 slot = corpse_pos + kSlotOffsets[s];
                if (map_.circular_wrap) {
                    slot.x = wrap_x(slot.x, map_.width);
                } else {
                    const float max_x = std::max(kMinMapMarginX, map_.width - kMinMapMarginX);
                    slot.x = std::clamp(slot.x, kMinMapMarginX, max_x);
                }
                slot.y = std::clamp(slot.y, road_min_y, road_max_y);
                slot.z = 0.0f;

                const float sdx = map_delta_x(map_, e.pos.x, slot.x);
                const float sdy = slot.y - e.pos.y;
                const float sdist = std::hypot(sdx, sdy);
                if (sdist < best_slot_dist) {
                    best_slot_dist = sdist;
                    best_slot = s;
                    best_slot_pos = slot;
                }
            }
            slot_used[best_slot] = true;

            if (collides_any_obstacle(map_, FootprintBox{best_slot_pos, e.half_w, e.half_d, e.height})) {
                best_slot_pos = find_clear_spawn(map_, best_slot_pos, e.half_w, e.half_d, e.height);
                best_slot_pos.z = 0.0f;
            }

            e.corpse_pos = corpse_pos;
            e.target_slot = best_slot_pos;
            e.approach_stuck_timer = 0.0f;

            const float dist_to_slot =
                std::hypot(map_delta_x(map_, e.pos.x, best_slot_pos.x), best_slot_pos.y - e.pos.y);
            if (dist_to_slot <= 14.0f && e.pos.z <= 0.5f) {
                enter_eating(e);
            } else {
                e.role = CinematicEnemyRole::ApproachCorpse;
                e.anim = CinematicAnimKind::Walk;
                e.anim_fps = next_range(7.2f, 8.8f);
            }
        }
    }

    // Remaining unassigned infected wander lazily or stand still
    for (std::size_t i = 0; i < enemies_.size(); ++i) {
        if (assigned[i]) continue;
        auto& e = enemies_[i];
        const float still_chance = e.prefers_still ? 0.75f : 0.45f;
        if (next_unit() < still_chance) {
            enter_stay_still(e);
        } else {
            enter_wander(e);
        }
    }
}

void DefeatCinematic::update(float dt) {
    const float step = std::min(dt, 0.1f);
    if (!active_ || step <= 0.0f) {
        return;
    }
    elapsed_sec_ += step;

    const float wander_min_y = map_.road_y_min + kWanderTopMargin;
    const float wander_max_y = std::max(wander_min_y, map_.road_y_max - kWanderBottomMargin);
    const float wander_max_x = std::max(kWanderEdgeX, map_.width - kWanderEdgeX);

    for (auto& e : enemies_) {
        // Let airborne jumpers drop naturally under gravity before horizontal choreography
        if (e.pos.z > 0.0f || e.vel_z > 0.0f) {
            e.pos.z += e.vel_z * step;
            e.vel_z -= kCinematicGravityZ * step;
            if (e.pos.z <= 0.0f) {
                e.pos.z = 0.0f;
                e.vel_z = 0.0f;
            }
            if (e.pos.z > 0.0f) {
                continue;
            }
        }

        switch (e.role) {
            case CinematicEnemyRole::ApproachCorpse: {
                const float dx = map_delta_x(map_, e.pos.x, e.target_slot.x);
                const float dy = e.target_slot.y - e.pos.y;
                const float dist = std::hypot(dx, dy);
                if (dist <= 12.0f) {
                    enter_eating(e);
                    break;
                }

                const float spd = std::clamp(e.walk_speed * 0.85f, 55.0f, 95.0f);
                const float vx = (dx / dist) * spd;
                const float vy = (dy / dist) * spd * 0.72f;
                if (std::abs(dx) > 2.0f) {
                    e.facing_right = (dx >= 0.0f);
                }

                bool moved = try_move(e, vx * step, vy * step);
                if (!moved && std::abs(dx) > 10.0f) {
                    // Steer vertically away from the nearer road curb to slip around obstacles
                    const float road_mid = (map_.road_y_min + map_.road_y_max) * 0.5f;
                    const float steer_dir = (e.pos.y < road_mid) ? 1.0f : -1.0f;
                    moved = try_move(e, 0.0f, steer_dir * spd * 0.65f * step);
                }

                if (moved) {
                    e.approach_stuck_timer = 0.0f;
                } else {
                    e.approach_stuck_timer += step;
                    if (e.approach_stuck_timer >= 1.5f) {
                        const float cdx = map_delta_x(map_, e.pos.x, e.corpse_pos.x);
                        const float cdy = e.corpse_pos.y - e.pos.y;
                        if (std::hypot(cdx, cdy) <= 130.0f) {
                            enter_eating(e);
                        } else {
                            enter_stay_still(e);
                        }
                    }
                }
                break;
            }

            case CinematicEnemyRole::Eating: {
                const float cdx = map_delta_x(map_, e.pos.x, e.corpse_pos.x);
                if (std::abs(cdx) > 1.0f) {
                    e.facing_right = (cdx >= 0.0f);
                }
                if (!e.has_dedicated_eat_clip) {
                    e.state_timer -= step;
                    if (e.state_timer <= 0.0f) {
                        e.eat_swing_active = !e.eat_swing_active;
                        if (e.eat_swing_active) {
                            e.anim = CinematicAnimKind::Eat;
                            e.anim_fps = 8.0f;
                            e.state_timer = next_range(0.75f, 1.05f);
                        } else {
                            e.anim = CinematicAnimKind::EatPauseIdle;
                            e.anim_fps = 6.5f;
                            e.state_timer = next_range(1.1f, 2.2f);
                        }
                    }
                }
                break;
            }

            case CinematicEnemyRole::Wander: {
                e.state_timer -= step;
                if ((e.pos.y <= wander_min_y && e.wander_vy < 0.0f) ||
                    (e.pos.y >= wander_max_y && e.wander_vy > 0.0f)) {
                    e.wander_vy = -e.wander_vy;
                }
                if (!map_.circular_wrap &&
                    ((e.pos.x <= kWanderEdgeX && e.wander_vx < 0.0f) ||
                     (e.pos.x >= wander_max_x && e.wander_vx > 0.0f))) {
                    e.wander_vx = -e.wander_vx;
                }
                if (std::abs(e.wander_vx) > 0.5f) {
                    e.facing_right = (e.wander_vx >= 0.0f);
                }

                const bool moved = try_move(e, e.wander_vx * step, e.wander_vy * step);
                if (!moved || e.state_timer <= 0.0f) {
                    enter_stay_still(e);
                }
                break;
            }

            case CinematicEnemyRole::StayStill: {
                e.anim = CinematicAnimKind::Idle;
                e.state_timer -= step;
                if (e.state_timer <= 0.0f) {
                    const float keep_still_chance = e.prefers_still ? 0.72f : 0.45f;
                    if (next_unit() < keep_still_chance) {
                        if (next_unit() < 0.30f) {
                            e.facing_right = !e.facing_right;
                        }
                        enter_stay_still(e);
                    } else {
                        enter_wander(e);
                    }
                }
                break;
            }
        }
    }
}

Vec3 DefeatCinematic::camera_target() const noexcept {
    if (!has_focal_point_) {
        return Vec3{};
    }
    const float drift_amp = std::min(1.0f, elapsed_sec_ / 3.0f) * 165.0f;
    const float drift_x = std::sin(elapsed_sec_ * 0.18f) * drift_amp;
    const float target_y = (map_.road_y_min + map_.road_y_max) * 0.52f;
    return Vec3{focal_point_.x + drift_x, target_y, 0.0f};
}

const DefeatEnemyState* DefeatCinematic::find_enemy(std::uint32_t entity_id) const noexcept {
    auto it = index_by_id_.find(entity_id);
    if (it == index_by_id_.end()) {
        return nullptr;
    }
    return &enemies_[it->second];
}

} // namespace undying::client
