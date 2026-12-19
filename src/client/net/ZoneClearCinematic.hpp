#pragma once

#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"
#include "world/MapSpatial.hpp"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace undying::client {

enum class ZoneClearSoldierPhase : std::uint8_t {
    Regroup = 0,
    Reload,
    HoldFormation,
    VictoryPatrol,
    PatrolPause,
};

enum class ZoneClearSoldierAnim : std::uint8_t {
    Idle = 0,
    Walk,
    Run,
    Reload,
};

enum class ZoneClearEventKind : std::uint8_t {
    ZoneClearedFlare = 0,
    SoldierRevived,
    ReloadClick,
};

struct ZoneClearEvent {
    ZoneClearEventKind kind = ZoneClearEventKind::ZoneClearedFlare;
    Vec3 pos{};
    float radius = 64.0f;
};

struct ZoneClearSoldierInput {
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

struct ZoneClearSoldierState {
    std::uint32_t entity_id = 0;
    float half_w = 20.0f;
    float half_d = 12.0f;
    float height = 96.0f;
    float walk_speed = 190.0f;
    float sprint_speed = 310.0f;
    bool is_local_player = false;

    Vec3 pos{};
    bool facing_right = true;
    ZoneClearSoldierPhase phase = ZoneClearSoldierPhase::Regroup;
    ZoneClearSoldierAnim anim = ZoneClearSoldierAnim::Idle;
    float anim_fps = 7.0f;

    Vec3 rally_slot{};
    float formation_y = 900.0f;
    float phase_timer = 0.0f;
    float stuck_timer = 0.0f;
    float glance_timer = 0.0f;
};

/// Client-driven Clear the Zone victory choreography: downed teammates recover, the squad
/// regroups into staggered formation, reloads, and patrols calmly down the cleared street
/// with periodic perimeter pauses.
class ZoneClearCinematic {
public:
    void reset() noexcept;
    void begin(const MapDef& map, std::uint32_t seed, const std::vector<ZoneClearSoldierInput>& living_soldiers);
    void update(float dt);
    std::vector<ZoneClearEvent> drain_events();

    bool active() const noexcept { return active_; }
    float elapsed_sec() const noexcept { return elapsed_sec_; }
    float patrol_dir() const noexcept { return patrol_dir_; }
    Vec3 camera_target() const noexcept;

    const std::vector<ZoneClearSoldierState>& soldiers() const noexcept { return soldiers_; }
    const ZoneClearSoldierState* find_soldier(std::uint32_t entity_id) const noexcept;

private:
    std::uint32_t next_u32() noexcept;
    float next_unit() noexcept;
    float next_range(float min_val, float max_val) noexcept;
    bool try_move_box(Vec3& pos, float half_w, float half_d, float height, float dx, float dy) const noexcept;
    void enter_reload(ZoneClearSoldierState& s) noexcept;

    MapDef map_{};
    bool active_ = false;
    float elapsed_sec_ = 0.0f;
    float rally_x_ = 0.0f;
    float patrol_dir_ = 1.0f;
    float patrol_leg_timer_ = 0.0f;
    float patrol_pause_timer_ = 0.0f;
    bool squad_patrolling_ = false;
    bool squad_paused_ = false;
    bool reverse_after_pause_ = false;
    bool reload_sfx_emitted_ = false;
    std::uint32_t rng_state_ = 0xC1EA7001u;

    std::vector<ZoneClearSoldierState> soldiers_;
    std::vector<ZoneClearEvent> events_;
    std::unordered_map<std::uint32_t, std::size_t> index_by_id_;
};

} // namespace undying::client
