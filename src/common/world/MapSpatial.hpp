#pragma once

#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"

namespace undying {

/// Computes signed horizontal delta from `from_x` to `to_x`, honoring circular map wrapping.
float map_delta_x(const MapDef& map, float from_x, float to_x) noexcept;

/// Returns the first obstacle intersecting `box`, or nullptr if clear.
const ObstaclePlacement* find_blocking_obstacle(const MapDef& map, const FootprintBox& box) noexcept;

/// True if `box` overlaps any static obstacle on `map`.
bool collides_any_obstacle(const MapDef& map, const FootprintBox& box) noexcept;

/// Finds an obstacle-free spawn position near `desired` within the walkable road band.
Vec3 find_clear_spawn(const MapDef& map, Vec3 desired, float half_w, float half_d, float height) noexcept;

/// Returns a copy of `base_map` tiled horizontally `repeats` times (clamped to >= 1).
/// Odd tiles mirror obstacle X within the tile so repeated layouts feel less repetitive
/// while preserving walkable gaps and obstacle density.
MapDef repeat_map_horizontally(const MapDef& base_map, int repeats);

} // namespace undying
