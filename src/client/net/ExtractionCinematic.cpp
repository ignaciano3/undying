#include "net/ExtractionCinematic.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace undying::client {

namespace {

constexpr float kCinematicGravityZ = 980.0f;
constexpr float kMinMapMarginX = 48.0f;
constexpr float kRoadTopMargin = 8.0f;
constexpr float kRoadBottomMargin = 12.0f;
constexpr float kMarchReleaseSec = 2.25f;
constexpr float kForceMarchSec = 3.20f;
constexpr float kReloadDurationSec = 1.05f;
constexpr float kBombSpawnZ = 780.0f;
constexpr float kBombVelZ = -1150.0f;
constexpr float kBombBlastRx = 260.0f;
constexpr float kBombBlastRy = 140.0f;
constexpr float kBombGlowRadius = 235.0f;
constexpr std::size_t kMinBombs = 3;
constexpr std::size_t kMaxBombs = 6;
constexpr std::size_t kMaxTargetedBombs = 4;

} // namespace

void ExtractionCinematic::reset() noexcept {
    map_ = MapDef{};
    active_ = false;
    elapsed_sec_ = 0.0f;
    beacon_x_ = 0.0f;
    exit_x_ = 0.0f;
    rng_state_ = 0xE77AC701u;
    soldiers_.clear();
    enemies_.clear();
    bombs_.clear();
    events_.clear();
    soldier_index_by_id_.clear();
    enemy_index_by_id_.clear();
}

std::uint32_t ExtractionCinematic::next_u32() noexcept {
    rng_state_ = rng_state_ * 1664525u + 1013904223u;
    return rng_state_;
}

float ExtractionCinematic::next_unit() noexcept {
    return static_cast<float>((next_u32() >> 8) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float ExtractionCinematic::next_range(float min_val, float max_val) noexcept {
    return min_val + (max_val - min_val) * next_unit();
}

bool ExtractionCinematic::try_move_box(Vec3& pos, float half_w, float half_d, float height, float dx, float dy,
                                       bool clamp_map_x) const noexcept {
    bool moved = false;
    const float min_y = map_.road_y_min + kRoadTopMargin;
    const float max_y = std::max(min_y, map_.road_y_max - kRoadBottomMargin);

    if (std::abs(dx) > 0.0001f) {
        Vec3 cand = pos;
        cand.x += dx;
        if (clamp_map_x) {
            const float max_x = std::max(kMinMapMarginX, map_.width - kMinMapMarginX);
            cand.x = std::clamp(cand.x, kMinMapMarginX, max_x);
        }
        if (std::abs(cand.x - pos.x) > 0.0001f &&
            (!clamp_map_x || !collides_any_obstacle(map_, FootprintBox{cand, half_w, half_d, height}))) {
            pos.x = cand.x;
            moved = true;
        }
    }

    if (std::abs(dy) > 0.0001f) {
        Vec3 cand = pos;
        cand.y = std::clamp(cand.y + dy, min_y, max_y);
        if (std::abs(cand.y - pos.y) > 0.0001f &&
            (!clamp_map_x || !collides_any_obstacle(map_, FootprintBox{cand, half_w, half_d, height}))) {
            pos.y = cand.y;
            moved = true;
        }
    }

    return moved;
}

void ExtractionCinematic::begin(const MapDef& map, std::uint32_t seed, float extraction_x,
                                const std::vector<ExtractionSoldierInput>& living_soldiers,
                                const std::vector<ExtractionEnemyInput>& living_enemies) {
    reset();
    map_ = map;
    active_ = true;
    rng_state_ = (seed != 0 ? seed : 0xE77AC701u) ^ 0x9E3779B9u;

    beacon_x_ = (extraction_x > 100.0f) ? extraction_x : std::max(300.0f, map_.width - 420.0f);
    const float road_mid_y = (map_.road_y_min + map_.road_y_max) * 0.5f;
    exit_x_ = std::min(map_.width + 180.0f, beacon_x_ + 1150.0f);

    const float road_min_slot_y = map_.road_y_min + 34.0f;
    const float road_max_slot_y = std::max(road_min_slot_y, map_.road_y_max - 34.0f);
    const float max_map_x = std::max(kMinMapMarginX, map_.width - kMinMapMarginX);

    // Emit initial flare and two flanking smoke screen pops around the extraction beacon
    events_.push_back({ExtractionEventKind::BeaconFlare, Vec3{beacon_x_, road_mid_y, 48.0f}, 260.0f});
    events_.push_back(
        {ExtractionEventKind::SmokePop, Vec3{std::max(64.0f, beacon_x_ - 110.0f), road_mid_y + 18.0f, 16.0f}, 135.0f});
    events_.push_back({ExtractionEventKind::SmokePop,
                       Vec3{std::min(map_.width - 64.0f, beacon_x_ + 85.0f), road_mid_y - 14.0f, 16.0f}, 135.0f});

    // Sort soldiers deterministically by entity_id and assign staggered rally slots
    std::vector<ExtractionSoldierInput> sorted_soldiers = living_soldiers;
    std::sort(sorted_soldiers.begin(), sorted_soldiers.end(),
              [](const ExtractionSoldierInput& a, const ExtractionSoldierInput& b) { return a.entity_id < b.entity_id; });

    constexpr std::array<float, 4> kSlotOffsetsX{{-70.0f, -25.0f, 20.0f, -110.0f}};
    soldiers_.reserve(sorted_soldiers.size());
    soldier_index_by_id_.reserve(sorted_soldiers.size());
    for (std::size_t i = 0; i < sorted_soldiers.size(); ++i) {
        const auto& inp = sorted_soldiers[i];
        ExtractionSoldierState st;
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

        const float slot_x = std::clamp(beacon_x_ + kSlotOffsetsX[i % kSlotOffsetsX.size()], kMinMapMarginX, max_map_x);
        const float y_frac =
            (sorted_soldiers.size() <= 1) ? 0.5f : (static_cast<float>(i) / static_cast<float>(sorted_soldiers.size() - 1));
        const float slot_y = road_min_slot_y + (road_max_slot_y - road_min_slot_y) * y_frac;
        Vec3 slot = find_clear_spawn(map_, Vec3{slot_x, slot_y, 0.0f}, st.half_w, st.half_d, st.height);
        slot.z = 0.0f;
        st.rally_slot = slot;
        st.march_y = slot.y;

        if (inp.was_downed) {
            events_.push_back({ExtractionEventKind::SoldierRevived, Vec3{st.pos.x, st.pos.y, 24.0f}, 68.0f});
        }

        const float dist = std::hypot(slot.x - st.pos.x, slot.y - st.pos.y);
        if (dist <= 24.0f) {
            st.phase = ExtractionSoldierPhase::Reload;
            st.anim = ExtractionSoldierAnim::Reload;
            st.anim_fps = 11.0f;
            st.phase_timer = kReloadDurationSec;
            st.facing_right = (st.pos.x <= beacon_x_) ? false : true;
        } else {
            st.phase = ExtractionSoldierPhase::RallyToBeacon;
            if (dist > 180.0f) {
                st.anim = ExtractionSoldierAnim::Run;
                st.anim_fps = 13.0f;
            } else {
                st.anim = ExtractionSoldierAnim::Walk;
                st.anim_fps = 9.5f;
            }
            if (std::abs(slot.x - st.pos.x) > 2.0f) {
                st.facing_right = (slot.x >= st.pos.x);
            }
        }

        soldier_index_by_id_.emplace(st.entity_id, soldiers_.size());
        soldiers_.push_back(st);
    }

    // Sort living enemies deterministically and switch them to calm retreat / idle
    std::vector<ExtractionEnemyInput> sorted_enemies = living_enemies;
    std::sort(sorted_enemies.begin(), sorted_enemies.end(),
              [](const ExtractionEnemyInput& a, const ExtractionEnemyInput& b) { return a.entity_id < b.entity_id; });

    enemies_.reserve(sorted_enemies.size());
    enemy_index_by_id_.reserve(sorted_enemies.size());
    for (const auto& inp : sorted_enemies) {
        ExtractionEnemyState st;
        st.entity_id = inp.entity_id;
        st.half_w = inp.half_w;
        st.half_d = inp.half_d;
        st.height = inp.height;
        st.walk_speed = inp.walk_speed;
        st.pos = inp.pos;
        st.vel = Vec3{0.0f, 0.0f, inp.vel_z};
        st.alive = true;
        st.facing_right = (st.pos.x >= beacon_x_);
        st.anim = (next_unit() < 0.5f) ? ExtractionEnemyAnim::Idle : ExtractionEnemyAnim::Walk;
        st.anim_fps = 7.0f;
        st.state_timer = next_range(1.5f, 3.5f);
        enemy_index_by_id_.emplace(st.entity_id, enemies_.size());
        enemies_.push_back(st);
    }

    // Schedule covering airstrike barrage (3..6 bombs) sweeping behind the beacon
    struct BombTarget {
        float x = 0.0f;
        float y = 0.0f;
    };
    std::vector<BombTarget> targets;
    targets.reserve(kMaxBombs);

    std::vector<std::size_t> nearby_indices;
    for (std::size_t i = 0; i < enemies_.size(); ++i) {
        if (std::abs(enemies_[i].pos.x - beacon_x_) <= 1100.0f) {
            nearby_indices.push_back(i);
        }
    }
    std::sort(nearby_indices.begin(), nearby_indices.end(), [this](std::size_t a, std::size_t b) {
        const float da = std::abs(enemies_[a].pos.x - beacon_x_);
        const float db = std::abs(enemies_[b].pos.x - beacon_x_);
        if (std::abs(da - db) > 0.001f) {
            return da < db;
        }
        return enemies_[a].entity_id < enemies_[b].entity_id;
    });

    for (std::size_t idx : nearby_indices) {
        if (targets.size() >= kMaxTargetedBombs) break;
        const Vec3& epos = enemies_[idx].pos;
        bool too_close = false;
        for (const auto& t : targets) {
            if (std::abs(t.x - epos.x) < 110.0f) {
                too_close = true;
                break;
            }
        }
        if (!too_close) {
            targets.push_back({epos.x, epos.y});
        }
    }

    const float road_span = std::max(20.0f, map_.road_y_max - map_.road_y_min);
    constexpr std::array<float, 3> kCoverOffsetsX{{-240.0f, -450.0f, -660.0f}};
    constexpr std::array<float, 3> kCoverFracsY{{0.32f, 0.68f, 0.45f}};
    const float min_bomb_x = std::min(96.0f, map_.width * 0.5f);
    const float max_bomb_x = std::max(min_bomb_x, map_.width - 96.0f);
    for (std::size_t i = 0; i < kCoverOffsetsX.size() && targets.size() < kMinBombs; ++i) {
        const float tx = std::clamp(beacon_x_ + kCoverOffsetsX[i], min_bomb_x, max_bomb_x);
        const float ty = map_.road_y_min + road_span * kCoverFracsY[i];
        targets.push_back({tx, ty});
    }
    if (targets.size() > kMaxBombs) {
        targets.resize(kMaxBombs);
    }

    bombs_.reserve(targets.size());
    for (std::size_t i = 0; i < targets.size(); ++i) {
        ExtractionBombState bomb;
        bomb.bomb_id = static_cast<std::uint32_t>(i + 1);
        bomb.pos = Vec3{targets[i].x, targets[i].y, kBombSpawnZ};
        bomb.vel_z = kBombVelZ;
        bomb.delay_sec = 0.05f + static_cast<float>(i) * 0.22f;
        bomb.spawned = false;
        bomb.detonated = false;
        bombs_.push_back(bomb);
    }
}

void ExtractionCinematic::update(float dt) {
    const float step = std::min(dt, 0.1f);
    if (!active_ || step <= 0.0f) {
        return;
    }
    elapsed_sec_ += step;

    // 1. Update covering airstrike bombs
    for (auto& bomb : bombs_) {
        if (bomb.detonated) continue;
        if (!bomb.spawned) {
            bomb.delay_sec -= step;
            if (bomb.delay_sec <= 0.0f) {
                bomb.spawned = true;
            } else {
                continue;
            }
        }
        bomb.pos.z += bomb.vel_z * step;
        if (bomb.pos.z <= 0.0f) {
            bomb.pos.z = 0.0f;
            bomb.detonated = true;
            events_.push_back(
                {ExtractionEventKind::BombImpact, Vec3{bomb.pos.x, bomb.pos.y, 26.0f}, kBombGlowRadius});

            for (auto& e : enemies_) {
                if (!e.alive) continue;
                const FootprintBox box{e.pos, e.half_w, e.half_d, e.height};
                if (box.within_elliptical_aoe(bomb.pos.x, bomb.pos.y, kBombBlastRx, kBombBlastRy)) {
                    e.alive = false;
                    e.anim = ExtractionEnemyAnim::Dead;
                    e.anim_fps = 9.0f;
                    const float push_dir = (e.pos.x <= beacon_x_) ? -1.0f : 1.0f;
                    e.vel.x = push_dir * next_range(160.0f, 250.0f);
                    e.vel.z = next_range(150.0f, 220.0f);
                }
            }
        }
    }

    // 2. Update squad soldiers
    const bool march_released = (elapsed_sec_ >= kMarchReleaseSec);
    const float road_mid = (map_.road_y_min + map_.road_y_max) * 0.5f;
    for (auto& s : soldiers_) {
        switch (s.phase) {
            case ExtractionSoldierPhase::RallyToBeacon: {
                if (elapsed_sec_ >= kForceMarchSec) {
                    s.phase = ExtractionSoldierPhase::ExtractMarch;
                    s.anim = ExtractionSoldierAnim::Walk;
                    s.anim_fps = 9.5f;
                    s.facing_right = true;
                    s.stuck_timer = 0.0f;
                    break;
                }
                const float dx = s.rally_slot.x - s.pos.x;
                const float dy = s.rally_slot.y - s.pos.y;
                const float dist = std::hypot(dx, dy);
                if (dist <= 16.0f) {
                    s.phase = ExtractionSoldierPhase::Reload;
                    s.anim = ExtractionSoldierAnim::Reload;
                    s.anim_fps = 11.0f;
                    s.phase_timer = kReloadDurationSec;
                    s.facing_right = false;
                    s.stuck_timer = 0.0f;
                    break;
                }
                const bool far = (dist > 180.0f);
                const float spd = far ? (s.sprint_speed * 0.85f) : (s.walk_speed * 0.90f);
                s.anim = far ? ExtractionSoldierAnim::Run : ExtractionSoldierAnim::Walk;
                s.anim_fps = far ? 13.0f : 9.5f;
                const float vx = (dx / dist) * spd;
                const float vy = (dy / dist) * spd * 0.72f;
                if (std::abs(dx) > 2.0f) {
                    s.facing_right = (dx >= 0.0f);
                }
                bool moved = try_move_box(s.pos, s.half_w, s.half_d, s.height, vx * step, vy * step, true);
                if (!moved && std::abs(dx) > 10.0f) {
                    const float steer_dir = (s.pos.y < road_mid) ? 1.0f : -1.0f;
                    moved = try_move_box(s.pos, s.half_w, s.half_d, s.height, 0.0f, steer_dir * spd * 0.65f * step,
                                         true);
                }
                if (moved) {
                    s.stuck_timer = 0.0f;
                } else {
                    s.stuck_timer += step;
                    if (s.stuck_timer >= 1.2f) {
                        s.phase = ExtractionSoldierPhase::Reload;
                        s.anim = ExtractionSoldierAnim::Reload;
                        s.anim_fps = 11.0f;
                        s.phase_timer = kReloadDurationSec;
                        s.facing_right = false;
                        s.stuck_timer = 0.0f;
                    }
                }
                break;
            }

            case ExtractionSoldierPhase::Reload: {
                s.phase_timer -= step;
                if (s.phase_timer <= 0.0f) {
                    s.phase = ExtractionSoldierPhase::HoldForMarch;
                    s.anim = ExtractionSoldierAnim::Idle;
                    s.anim_fps = 7.0f;
                    s.facing_right = true;
                }
                break;
            }

            case ExtractionSoldierPhase::HoldForMarch: {
                if (march_released) {
                    s.phase = ExtractionSoldierPhase::ExtractMarch;
                    s.anim = ExtractionSoldierAnim::Walk;
                    s.anim_fps = 9.5f;
                    s.facing_right = true;
                }
                break;
            }

            case ExtractionSoldierPhase::ExtractMarch: {
                s.facing_right = true;
                s.anim = ExtractionSoldierAnim::Walk;
                s.anim_fps = 9.5f;
                const float vx = std::clamp(s.walk_speed * 0.68f, 95.0f, 125.0f);
                const float dy = s.march_y - s.pos.y;
                const float vy = std::clamp(dy * 2.0f, -60.0f, 60.0f);
                if (s.pos.x < map_.width - kMinMapMarginX) {
                    const bool moved =
                        try_move_box(s.pos, s.half_w, s.half_d, s.height, vx * step, vy * step, true);
                    if (!moved) {
                        const float steer_dir = (s.pos.y < road_mid) ? 1.0f : -1.0f;
                        if (!try_move_box(s.pos, s.half_w, s.half_d, s.height, 0.0f, steer_dir * vx * 0.75f * step,
                                          true)) {
                            // Ensure march always progresses cleanly past the right edge
                            s.pos.x += vx * step;
                        }
                    }
                } else {
                    s.pos.x += vx * step;
                    s.pos.y += vy * step;
                }
                if (s.pos.x >= exit_x_) {
                    s.pos.x = exit_x_;
                    s.phase = ExtractionSoldierPhase::Extracted;
                    s.anim = ExtractionSoldierAnim::Idle;
                }
                break;
            }

            case ExtractionSoldierPhase::Extracted:
                break;
        }
    }

    // 3. Update enemies (blast knockback/gravity + calm retreat/idle for survivors)
    const float max_map_x = std::max(kMinMapMarginX, map_.width - kMinMapMarginX);
    for (auto& e : enemies_) {
        if (std::abs(e.vel.x) > 1.0f) {
            e.pos.x = std::clamp(e.pos.x + e.vel.x * step, kMinMapMarginX, max_map_x);
            e.vel.x *= std::exp(-5.0f * step);
            if (std::abs(e.vel.x) <= 1.0f) {
                e.vel.x = 0.0f;
            }
        }
        if (e.pos.z > 0.0f || e.vel.z > 0.0f) {
            e.pos.z += e.vel.z * step;
            e.vel.z -= kCinematicGravityZ * step;
            if (e.pos.z <= 0.0f) {
                e.pos.z = 0.0f;
                e.vel.z = 0.0f;
            }
        }
        if (!e.alive || e.pos.z > 0.0f) {
            continue;
        }

        e.state_timer -= step;
        if (e.state_timer <= 0.0f) {
            e.anim = (next_unit() < 0.5f) ? ExtractionEnemyAnim::Idle : ExtractionEnemyAnim::Walk;
            e.anim_fps = 7.0f;
            e.state_timer = next_range(1.5f, 3.5f);
        }

        if (e.anim == ExtractionEnemyAnim::Walk) {
            const float away_dir = (e.pos.x <= beacon_x_) ? -1.0f : 1.0f;
            e.facing_right = (away_dir >= 0.0f);
            const float spd = std::clamp(e.walk_speed * 0.50f, 35.0f, 52.0f);
            const bool moved = try_move_box(e.pos, e.half_w, e.half_d, e.height, away_dir * spd * step, 0.0f, true);
            if (!moved) {
                e.anim = ExtractionEnemyAnim::Idle;
                e.state_timer = next_range(1.5f, 3.5f);
            }
        }
    }
}

std::vector<ExtractionEvent> ExtractionCinematic::drain_events() {
    std::vector<ExtractionEvent> out;
    out.swap(events_);
    return out;
}

Vec3 ExtractionCinematic::camera_target() const noexcept {
    if (!active_) {
        return Vec3{};
    }
    const float pan_t = std::clamp((elapsed_sec_ - kMarchReleaseSec) / 7.0f, 0.0f, 1.0f);
    const float target_x = (beacon_x_ - 220.0f) + 220.0f * pan_t;
    const float target_y = (map_.road_y_min + map_.road_y_max) * 0.52f;
    return Vec3{target_x, target_y, 0.0f};
}

const ExtractionSoldierState* ExtractionCinematic::find_soldier(std::uint32_t entity_id) const noexcept {
    auto it = soldier_index_by_id_.find(entity_id);
    if (it == soldier_index_by_id_.end()) {
        return nullptr;
    }
    return &soldiers_[it->second];
}

const ExtractionEnemyState* ExtractionCinematic::find_enemy(std::uint32_t entity_id) const noexcept {
    auto it = enemy_index_by_id_.find(entity_id);
    if (it == enemy_index_by_id_.end()) {
        return nullptr;
    }
    return &enemies_[it->second];
}

} // namespace undying::client
