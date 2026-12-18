#pragma once

#include "SimTypes.hpp"

#include <cstdint>
#include <string_view>

namespace undying::server::ai {

/// Computes signed horizontal delta from `from_x` to `to_x`, honoring circular map wrapping.
float delta_x(const MapDef& map, float from_x, float to_x) noexcept;

/// Returns the first obstacle intersecting `box`, or nullptr if clear.
const ObstaclePlacement* find_blocking_obstacle(const MapDef& map, const FootprintBox& box) noexcept;

/// True if `box` overlaps any static obstacle on `map`.
bool collides_any_obstacle(const MapDef& map, const FootprintBox& box) noexcept;

/// Finds an obstacle-free spawn position near `desired` within the walkable road band.
Vec3 find_clear_spawn(const MapDef& map, Vec3 desired, float half_w, float half_d, float height) noexcept;

/// Picks a depth lane offset from `target_y`, flipping sides if clamped too close to the road edge.
float pick_offlane_y(const MapDef& map, float target_y, float preferred_offset) noexcept;

/// Deterministically assigns an off-lane flanking offset for an enemy based on its ID, seed, and profile.
float compute_initial_flank_offset(std::uint32_t entity_id, std::uint32_t seed,
                                   std::string_view behavior_profile) noexcept;

/// Computes normalized 2.5D movement inputs `(out_mx, out_my)` toward `(dx_target, dy_target)`
/// while probing ahead for obstacles and maintaining hysteresis on active detours.
void compute_steering(const MapDef& map, const SimActor& actor, ActorAIState& nav, float dx_target, float dy_target,
                      float speed, float dt, float depth_ratio, float& out_mx, float& out_my) noexcept;

/// Estimates horizontal travel distance of a thrown grenade for a normalized charge ratio in [0, 1].
float estimate_grenade_distance(float charge_ratio) noexcept;

/// Estimates horizontal travel distance using the configured throw ballistics of `projectile`.
float estimate_grenade_distance(float charge_ratio, const ProjectileDef& projectile) noexcept;

/// Solves for the normalized grenade throw charge needed to reach `target_abs_dx`.
float solve_grenade_charge_for_distance(float target_abs_dx) noexcept;

/// Solves for the normalized throw charge using `projectile`'s configured throw ballistics.
float solve_grenade_charge_for_distance(float target_abs_dx, const ProjectileDef& projectile) noexcept;

} // namespace undying::server::ai
