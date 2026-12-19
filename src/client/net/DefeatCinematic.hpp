#pragma once

#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"
#include "world/MapSpatial.hpp"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace undying::client {

enum class CinematicEnemyRole : std::uint8_t {
    ApproachCorpse = 0,
    Eating,
    Wander,
    StayStill,
};

enum class CinematicAnimKind : std::uint8_t {
    Idle = 0,
    Walk,
    Eat,
    EatPauseIdle,
};

struct DefeatCorpseInput {
    std::uint32_t entity_id = 0;
    std::uint32_t owner_player_id = 0;
    Vec3 pos{};
    bool is_local_player = false;
    bool is_human = false;
};

struct DefeatEnemyInput {
    std::uint32_t entity_id = 0;
    Vec3 pos{};
    float vel_z = 0.0f;
    float half_w = 18.0f;
    float half_d = 11.0f;
    float height = 92.0f;
    float walk_speed = 85.0f;
    bool facing_right = true;
    bool has_dedicated_eat_clip = false;
    bool prefers_still = false;
};

struct DefeatEnemyState {
    std::uint32_t entity_id = 0;
    float half_w = 18.0f;
    float half_d = 11.0f;
    float height = 92.0f;
    float walk_speed = 85.0f;
    bool has_dedicated_eat_clip = false;
    bool prefers_still = false;

    Vec3 pos{};
    float vel_z = 0.0f;
    bool facing_right = true;

    CinematicEnemyRole role = CinematicEnemyRole::StayStill;
    CinematicAnimKind anim = CinematicAnimKind::Idle;
    float anim_fps = 7.0f;
    float anim_phase = 0.0f;

    Vec3 corpse_pos{};
    Vec3 target_slot{};
    float approach_stuck_timer = 0.0f;
    float state_timer = 0.0f;
    float wander_vx = 0.0f;
    float wander_vy = 0.0f;
    bool eat_swing_active = false;
};

/// Client-driven post-defeat choreography where nearby infected gather and feed on fallen
/// soldiers while the rest wander or stand idle across the street.
class DefeatCinematic {
public:
    static constexpr float kFeastEngageRadius = 380.0f;
    static constexpr float kFallbackFeastRadius = 760.0f;
    static constexpr std::size_t kMaxFeastersPerCorpse = 4;
    static constexpr std::size_t kFallbackMaxFeasters = 2;

    void reset() noexcept;
    void begin(const MapDef& map, std::uint32_t seed, const std::vector<DefeatCorpseInput>& corpses,
               const std::vector<DefeatEnemyInput>& living_enemies);
    void update(float dt);

    bool active() const noexcept { return active_; }
    float elapsed_sec() const noexcept { return elapsed_sec_; }
    bool has_focal_point() const noexcept { return has_focal_point_; }
    Vec3 focal_point() const noexcept { return focal_point_; }
    Vec3 camera_target() const noexcept;
    const std::vector<DefeatEnemyState>& enemies() const noexcept { return enemies_; }
    const DefeatEnemyState* find_enemy(std::uint32_t entity_id) const noexcept;

private:
    std::uint32_t next_u32() noexcept;
    float next_unit() noexcept;
    float next_range(float min_val, float max_val) noexcept;

    void enter_eating(DefeatEnemyState& e) noexcept;
    void enter_wander(DefeatEnemyState& e) noexcept;
    void enter_stay_still(DefeatEnemyState& e) noexcept;
    bool try_move(DefeatEnemyState& e, float dx, float dy) const noexcept;

    MapDef map_{};
    bool active_ = false;
    float elapsed_sec_ = 0.0f;
    bool has_focal_point_ = false;
    Vec3 focal_point_{};
    std::uint32_t rng_state_ = 0xD3ADFE57u;
    std::vector<DefeatEnemyState> enemies_;
    std::unordered_map<std::uint32_t, std::size_t> index_by_id_;
};

} // namespace undying::client
