#pragma once

#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"
#include "world/MapSpatial.hpp"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace undying::client {

enum class ExtractionSoldierPhase : std::uint8_t {
    RallyToBeacon = 0,
    Reload,
    HoldForMarch,
    ExtractMarch,
    Extracted,
};

enum class ExtractionSoldierAnim : std::uint8_t {
    Idle = 0,
    Walk,
    Run,
    Reload,
};

enum class ExtractionEnemyAnim : std::uint8_t {
    Idle = 0,
    Walk,
    Dead,
};

enum class ExtractionEventKind : std::uint8_t {
    BeaconFlare = 0,
    SmokePop,
    SoldierRevived,
    BombImpact,
};

struct ExtractionEvent {
    ExtractionEventKind kind = ExtractionEventKind::BeaconFlare;
    Vec3 pos{};
    float radius = 64.0f;
};

struct ExtractionSoldierInput {
    std::uint32_t entity_id = 0;
    Vec3 pos{};
    float half_w = 20.0f;
    float half_d = 12.0f;
    float height = 96.0f;
    float walk_speed = 190.0f;
    float sprint_speed = 310.0f;
    bool facing_right = true;
    bool was_downed = false;
    bool is_local_player = false;
};

struct ExtractionEnemyInput {
    std::uint32_t entity_id = 0;
    Vec3 pos{};
    float vel_z = 0.0f;
    float half_w = 18.0f;
    float half_d = 11.0f;
    float height = 92.0f;
    float walk_speed = 85.0f;
    bool facing_right = true;
};

struct ExtractionSoldierState {
    std::uint32_t entity_id = 0;
    float half_w = 20.0f;
    float half_d = 12.0f;
    float height = 96.0f;
    float walk_speed = 190.0f;
    float sprint_speed = 310.0f;
    bool is_local_player = false;

    Vec3 pos{};
    bool facing_right = true;
    ExtractionSoldierPhase phase = ExtractionSoldierPhase::RallyToBeacon;
    ExtractionSoldierAnim anim = ExtractionSoldierAnim::Idle;
    float anim_fps = 7.0f;

    Vec3 rally_slot{};
    float march_y = 900.0f;
    float phase_timer = 0.0f;
    float stuck_timer = 0.0f;
};

struct ExtractionEnemyState {
    std::uint32_t entity_id = 0;
    float half_w = 18.0f;
    float half_d = 11.0f;
    float height = 92.0f;
    float walk_speed = 85.0f;

    Vec3 pos{};
    Vec3 vel{};
    bool facing_right = true;
    bool alive = true;
    ExtractionEnemyAnim anim = ExtractionEnemyAnim::Idle;
    float anim_fps = 7.0f;
    float state_timer = 0.0f;
};

struct ExtractionBombState {
    std::uint32_t bomb_id = 0;
    Vec3 pos{};
    float vel_z = -1150.0f;
    float delay_sec = 0.0f;
    bool spawned = false;
    bool detonated = false;
};

/// Client-driven Campaign Extraction victory choreography: green flare and flanking smoke at
/// the beacon, covering airstrike barrage clearing the horde behind, squad reload, and evac
/// march off the right side of the street.
class ExtractionCinematic {
public:
    void reset() noexcept;
    void begin(const MapDef& map, std::uint32_t seed, float extraction_x,
               const std::vector<ExtractionSoldierInput>& living_soldiers,
               const std::vector<ExtractionEnemyInput>& living_enemies);
    void update(float dt);
    std::vector<ExtractionEvent> drain_events();

    bool active() const noexcept { return active_; }
    float elapsed_sec() const noexcept { return elapsed_sec_; }
    float beacon_x() const noexcept { return beacon_x_; }
    float exit_x() const noexcept { return exit_x_; }
    Vec3 camera_target() const noexcept;

    const std::vector<ExtractionSoldierState>& soldiers() const noexcept { return soldiers_; }
    const std::vector<ExtractionEnemyState>& enemies() const noexcept { return enemies_; }
    const std::vector<ExtractionBombState>& bombs() const noexcept { return bombs_; }
    const ExtractionSoldierState* find_soldier(std::uint32_t entity_id) const noexcept;
    const ExtractionEnemyState* find_enemy(std::uint32_t entity_id) const noexcept;

private:
    std::uint32_t next_u32() noexcept;
    float next_unit() noexcept;
    float next_range(float min_val, float max_val) noexcept;
    bool try_move_box(Vec3& pos, float half_w, float half_d, float height, float dx, float dy,
                      bool clamp_map_x) const noexcept;

    MapDef map_{};
    bool active_ = false;
    float elapsed_sec_ = 0.0f;
    float beacon_x_ = 0.0f;
    float exit_x_ = 0.0f;
    std::uint32_t rng_state_ = 0xE77AC701u;

    std::vector<ExtractionSoldierState> soldiers_;
    std::vector<ExtractionEnemyState> enemies_;
    std::vector<ExtractionBombState> bombs_;
    std::vector<ExtractionEvent> events_;
    std::unordered_map<std::uint32_t, std::size_t> soldier_index_by_id_;
    std::unordered_map<std::uint32_t, std::size_t> enemy_index_by_id_;
};

} // namespace undying::client
