#include "net/ZoneClearCinematic.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace undying::client {

namespace {

constexpr float kMinMapMarginX = 48.0f;
constexpr float kRoadTopMargin = 8.0f;
constexpr float kRoadBottomMargin = 12.0f;
constexpr float kPatrolEdgeMarginX = 150.0f;
constexpr float kPatrolReleaseSec = 2.20f;
constexpr float kForceReloadSec = 2.60f;
constexpr float kReloadDurationSec = 1.05f;
constexpr float kPatrolSpeed = 82.0f;
constexpr float kPatrolWalkFps = 8.5f;

} // namespace

void ZoneClearCinematic::reset() noexcept {
    map_ = MapDef{};
    active_ = false;
    elapsed_sec_ = 0.0f;
    rally_x_ = 0.0f;
    patrol_dir_ = 1.0f;
    patrol_leg_timer_ = 0.0f;
    patrol_pause_timer_ = 0.0f;
    squad_patrolling_ = false;
    squad_paused_ = false;
    reverse_after_pause_ = false;
    reload_sfx_emitted_ = false;
    rng_state_ = 0xC1EA7001u;
    soldiers_.clear();
    events_.clear();
    index_by_id_.clear();
}

std::uint32_t ZoneClearCinematic::next_u32() noexcept {
    rng_state_ = rng_state_ * 1664525u + 1013904223u;
    return rng_state_;
}

float ZoneClearCinematic::next_unit() noexcept {
    return static_cast<float>((next_u32() >> 8) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float ZoneClearCinematic::next_range(float min_val, float max_val) noexcept {
    return min_val + (max_val - min_val) * next_unit();
}

bool ZoneClearCinematic::try_move_box(Vec3& pos, float half_w, float half_d, float height, float dx,
                                      float dy) const noexcept {
    bool moved = false;
    const float min_y = map_.road_y_min + kRoadTopMargin;
    const float max_y = std::max(min_y, map_.road_y_max - kRoadBottomMargin);

    if (std::abs(dx) > 0.0001f) {
        Vec3 cand = pos;
        cand.x += dx;
        if (map_.circular_wrap) {
            cand.x = wrap_x(cand.x, map_.width);
        } else {
            const float max_x = std::max(kMinMapMarginX, map_.width - kMinMapMarginX);
            cand.x = std::clamp(cand.x, kMinMapMarginX, max_x);
        }
        if (std::abs(cand.x - pos.x) > 0.0001f &&
            !collides_any_obstacle(map_, FootprintBox{cand, half_w, half_d, height})) {
            pos.x = cand.x;
            moved = true;
        }
    }

    if (std::abs(dy) > 0.0001f) {
        Vec3 cand = pos;
        cand.y = std::clamp(cand.y + dy, min_y, max_y);
        if (std::abs(cand.y - pos.y) > 0.0001f &&
            !collides_any_obstacle(map_, FootprintBox{cand, half_w, half_d, height})) {
            pos.y = cand.y;
            moved = true;
        }
    }

    return moved;
}

void ZoneClearCinematic::enter_reload(ZoneClearSoldierState& s) noexcept {
    s.phase = ZoneClearSoldierPhase::Reload;
    s.anim = ZoneClearSoldierAnim::Reload;
    s.anim_fps = 11.0f;
    s.phase_timer = kReloadDurationSec;
    s.facing_right = (patrol_dir_ >= 0.0f);
    s.stuck_timer = 0.0f;
    if (!reload_sfx_emitted_) {
        reload_sfx_emitted_ = true;
        events_.push_back({ZoneClearEventKind::ReloadClick, Vec3{s.pos.x, s.pos.y, 48.0f}, 32.0f});
    }
}

void ZoneClearCinematic::begin(const MapDef& map, std::uint32_t seed,
                               const std::vector<ZoneClearSoldierInput>& living_soldiers) {
    reset();
    map_ = map;
    active_ = true;
    rng_state_ = (seed != 0 ? seed : 0xC1EA7001u) ^ 0x9E3779B9u;

    const float road_mid_y = (map_.road_y_min + map_.road_y_max) * 0.5f;
    float anchor_x = map_.width * 0.5f;
    float anchor_y = road_mid_y;

    bool found_local = false;
    for (const auto& s : living_soldiers) {
        if (s.is_local_player) {
            anchor_x = s.pos.x;
            anchor_y = s.pos.y;
            found_local = true;
            break;
        }
    }
    if (!found_local && !living_soldiers.empty()) {
        float sum_x = 0.0f;
        float sum_y = 0.0f;
        for (const auto& s : living_soldiers) {
            sum_x += s.pos.x;
            sum_y += s.pos.y;
        }
        const float inv = 1.0f / static_cast<float>(living_soldiers.size());
        anchor_x = sum_x * inv;
        anchor_y = sum_y * inv;
    }

    const float max_anchor_x = std::max(160.0f, map_.width - 160.0f);
    const float min_anchor_y = map_.road_y_min + 36.0f;
    const float max_anchor_y = std::max(min_anchor_y, map_.road_y_max - 36.0f);
    rally_x_ = std::clamp(anchor_x, 160.0f, max_anchor_x);
    const float rally_y = std::clamp(anchor_y, min_anchor_y, max_anchor_y);

    patrol_dir_ = (!map_.circular_wrap && rally_x_ > map_.width - 900.0f) ? -1.0f : 1.0f;

    events_.push_back({ZoneClearEventKind::ZoneClearedFlare, Vec3{rally_x_, rally_y, 44.0f}, 210.0f});

    // Sort deterministically by entity_id; local player receives leader slot 0.
    std::vector<ZoneClearSoldierInput> sorted = living_soldiers;
    std::sort(sorted.begin(), sorted.end(),
              [](const ZoneClearSoldierInput& a, const ZoneClearSoldierInput& b) { return a.entity_id < b.entity_id; });

    constexpr std::array<Vec3, 4> kSlotOffsets{{
        {32.0f, 0.0f, 0.0f},
        {-24.0f, 36.0f, 0.0f},
        {-36.0f, -36.0f, 0.0f},
        {-84.0f, 8.0f, 0.0f},
    }};
    const float min_slot_y = map_.road_y_min + 24.0f;
    const float max_slot_y = std::max(min_slot_y, map_.road_y_max - 24.0f);
    const float max_map_x = std::max(kMinMapMarginX, map_.width - kMinMapMarginX);

    std::size_t teammate_slot = 1;
    soldiers_.reserve(sorted.size());
    index_by_id_.reserve(sorted.size());
    for (const auto& inp : sorted) {
        std::size_t slot_idx = 0;
        if (inp.is_local_player || !found_local) {
            if (!inp.is_local_player) {
                slot_idx = teammate_slot - 1;
                ++teammate_slot;
            }
        } else {
            slot_idx = teammate_slot++;
        }
        const Vec3 off = kSlotOffsets[slot_idx % kSlotOffsets.size()];
        float slot_x = rally_x_ + off.x * patrol_dir_;
        if (map_.circular_wrap) {
            slot_x = wrap_x(slot_x, map_.width);
        } else {
            slot_x = std::clamp(slot_x, kMinMapMarginX, max_map_x);
        }
        const float slot_y = std::clamp(rally_y + off.y, min_slot_y, max_slot_y);
        Vec3 slot = find_clear_spawn(map_, Vec3{slot_x, slot_y, 0.0f}, inp.half_w, inp.half_d, inp.height);
        slot.z = 0.0f;

        ZoneClearSoldierState st;
        st.entity_id = inp.entity_id;
        st.half_w = inp.half_w;
        st.half_d = inp.half_d;
        st.height = inp.height;
        st.walk_speed = inp.walk_speed;
        st.sprint_speed = inp.sprint_speed;
        st.is_local_player = inp.is_local_player;
        st.pos = inp.pos;
        st.pos.z = 0.0f;
        st.facing_right = inp.facing_right;
        st.rally_slot = slot;
        st.formation_y = slot.y;

        if (inp.was_downed) {
            events_.push_back({ZoneClearEventKind::SoldierRevived, Vec3{st.pos.x, st.pos.y, 24.0f}, 68.0f});
        }

        const float dx = map_delta_x(map_, st.pos.x, slot.x);
        const float dy = slot.y - st.pos.y;
        const float dist = std::hypot(dx, dy);
        if (dist <= 22.0f) {
            enter_reload(st);
        } else {
            st.phase = ZoneClearSoldierPhase::Regroup;
            const bool far = (dist > 150.0f);
            st.anim = far ? ZoneClearSoldierAnim::Run : ZoneClearSoldierAnim::Walk;
            st.anim_fps = far ? 13.0f : 9.5f;
            if (std::abs(dx) > 2.0f) {
                st.facing_right = (dx >= 0.0f);
            }
        }

        index_by_id_.emplace(st.entity_id, soldiers_.size());
        soldiers_.push_back(st);
    }

    patrol_leg_timer_ = next_range(6.5f, 9.5f);
    patrol_pause_timer_ = 0.0f;
    squad_patrolling_ = false;
    squad_paused_ = false;
    reverse_after_pause_ = false;
}

void ZoneClearCinematic::update(float dt) {
    const float step = std::min(dt, 0.1f);
    if (!active_ || step <= 0.0f) {
        return;
    }
    elapsed_sec_ += step;

    const bool patrol_released = (elapsed_sec_ >= kPatrolReleaseSec);
    const float road_mid = (map_.road_y_min + map_.road_y_max) * 0.5f;

    // Squad-level patrol cadence (only runs once at least one soldier enters VictoryPatrol)
    if (squad_patrolling_) {
        if (!squad_paused_) {
            patrol_leg_timer_ -= step;
            bool hit_edge = false;
            if (!map_.circular_wrap) {
                for (const auto& s : soldiers_) {
                    if (s.phase != ZoneClearSoldierPhase::VictoryPatrol) continue;
                    if ((patrol_dir_ < 0.0f && s.pos.x <= kPatrolEdgeMarginX) ||
                        (patrol_dir_ > 0.0f && s.pos.x >= map_.width - kPatrolEdgeMarginX)) {
                        hit_edge = true;
                        break;
                    }
                }
            }
            if (patrol_leg_timer_ <= 0.0f || hit_edge) {
                squad_paused_ = true;
                patrol_pause_timer_ = next_range(2.0f, 3.0f);
                reverse_after_pause_ = hit_edge;
                for (auto& s : soldiers_) {
                    if (s.phase == ZoneClearSoldierPhase::VictoryPatrol) {
                        s.phase = ZoneClearSoldierPhase::PatrolPause;
                        s.anim = ZoneClearSoldierAnim::Idle;
                        s.anim_fps = 7.0f;
                        s.glance_timer = next_range(0.7f, 1.4f);
                    }
                }
            }
        } else {
            patrol_pause_timer_ -= step;
            if (patrol_pause_timer_ <= 0.0f) {
                if (reverse_after_pause_) {
                    patrol_dir_ = -patrol_dir_;
                    reverse_after_pause_ = false;
                }
                squad_paused_ = false;
                patrol_leg_timer_ = next_range(6.5f, 9.5f);
                for (auto& s : soldiers_) {
                    if (s.phase == ZoneClearSoldierPhase::PatrolPause) {
                        s.phase = ZoneClearSoldierPhase::VictoryPatrol;
                        s.anim = ZoneClearSoldierAnim::Walk;
                        s.anim_fps = kPatrolWalkFps;
                        s.facing_right = (patrol_dir_ >= 0.0f);
                    }
                }
            }
        }
    }

    for (auto& s : soldiers_) {
        switch (s.phase) {
            case ZoneClearSoldierPhase::Regroup: {
                if (elapsed_sec_ >= kForceReloadSec) {
                    enter_reload(s);
                    break;
                }
                const float dx = map_delta_x(map_, s.pos.x, s.rally_slot.x);
                const float dy = s.rally_slot.y - s.pos.y;
                const float dist = std::hypot(dx, dy);
                if (dist <= 16.0f) {
                    enter_reload(s);
                    break;
                }
                const bool far = (dist > 150.0f);
                const float spd = far ? (s.sprint_speed * 0.80f) : (s.walk_speed * 0.85f);
                s.anim = far ? ZoneClearSoldierAnim::Run : ZoneClearSoldierAnim::Walk;
                s.anim_fps = far ? 13.0f : 9.5f;
                if (std::abs(dx) > 2.0f) {
                    s.facing_right = (dx >= 0.0f);
                }
                const float vx = (dx / dist) * spd;
                const float vy = (dy / dist) * spd * 0.72f;
                bool moved = try_move_box(s.pos, s.half_w, s.half_d, s.height, vx * step, vy * step);
                if (!moved && std::abs(dx) > 10.0f) {
                    const float steer_dir = (s.pos.y < road_mid) ? 1.0f : -1.0f;
                    moved = try_move_box(s.pos, s.half_w, s.half_d, s.height, 0.0f, steer_dir * spd * 0.65f * step);
                }
                if (moved) {
                    s.stuck_timer = 0.0f;
                } else {
                    s.stuck_timer += step;
                    if (s.stuck_timer >= 1.1f) {
                        enter_reload(s);
                    }
                }
                break;
            }

            case ZoneClearSoldierPhase::Reload: {
                s.phase_timer -= step;
                if (s.phase_timer <= 0.0f) {
                    s.phase = ZoneClearSoldierPhase::HoldFormation;
                    s.anim = ZoneClearSoldierAnim::Idle;
                    s.anim_fps = 7.0f;
                    s.facing_right = (patrol_dir_ >= 0.0f);
                }
                break;
            }

            case ZoneClearSoldierPhase::HoldFormation: {
                if (patrol_released) {
                    squad_patrolling_ = true;
                    if (squad_paused_) {
                        s.phase = ZoneClearSoldierPhase::PatrolPause;
                        s.anim = ZoneClearSoldierAnim::Idle;
                        s.anim_fps = 7.0f;
                        s.glance_timer = next_range(0.7f, 1.4f);
                    } else {
                        s.phase = ZoneClearSoldierPhase::VictoryPatrol;
                        s.anim = ZoneClearSoldierAnim::Walk;
                        s.anim_fps = kPatrolWalkFps;
                    }
                    s.facing_right = (patrol_dir_ >= 0.0f);
                }
                break;
            }

            case ZoneClearSoldierPhase::VictoryPatrol: {
                s.facing_right = (patrol_dir_ >= 0.0f);
                s.anim = ZoneClearSoldierAnim::Walk;
                s.anim_fps = kPatrolWalkFps;
                const float vx = patrol_dir_ * kPatrolSpeed;
                const float vy = std::clamp((s.formation_y - s.pos.y) * 1.8f, -45.0f, 45.0f);
                const float prev_x = s.pos.x;
                try_move_box(s.pos, s.half_w, s.half_d, s.height, vx * step, vy * step);
                if (std::abs(map_delta_x(map_, prev_x, s.pos.x)) < 0.01f) {
                    const float steer_dir = (s.pos.y < road_mid) ? 1.0f : -1.0f;
                    try_move_box(s.pos, s.half_w, s.half_d, s.height, 0.0f, steer_dir * 65.0f * step);
                }
                break;
            }

            case ZoneClearSoldierPhase::PatrolPause: {
                s.anim = ZoneClearSoldierAnim::Idle;
                s.anim_fps = 7.0f;
                s.glance_timer -= step;
                if (s.glance_timer <= 0.0f) {
                    s.facing_right = !s.facing_right;
                    s.glance_timer = next_range(1.0f, 1.8f);
                }
                break;
            }
        }
    }
}

std::vector<ZoneClearEvent> ZoneClearCinematic::drain_events() {
    std::vector<ZoneClearEvent> out;
    out.swap(events_);
    return out;
}

Vec3 ZoneClearCinematic::camera_target() const noexcept {
    if (!active_) {
        return Vec3{};
    }
    float avg_x = rally_x_;
    if (!soldiers_.empty()) {
        float sum_x = 0.0f;
        for (const auto& s : soldiers_) {
            sum_x += s.pos.x;
        }
        avg_x = sum_x / static_cast<float>(soldiers_.size());
    }
    const float look_t = std::clamp(elapsed_sec_ / 2.5f, 0.0f, 1.0f);
    const float target_x = avg_x + patrol_dir_ * 90.0f * look_t;
    const float target_y = (map_.road_y_min + map_.road_y_max) * 0.52f;
    return Vec3{target_x, target_y, 0.0f};
}

const ZoneClearSoldierState* ZoneClearCinematic::find_soldier(std::uint32_t entity_id) const noexcept {
    auto it = index_by_id_.find(entity_id);
    if (it == index_by_id_.end()) {
        return nullptr;
    }
    return &soldiers_[it->second];
}

} // namespace undying::client
