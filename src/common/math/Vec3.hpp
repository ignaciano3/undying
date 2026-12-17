#pragma once

#include <cmath>

namespace undying {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f; // Depth across walkable street band
    float z = 0.0f; // Height above ground (0 = on road)

    constexpr Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }

    constexpr Vec3& operator+=(const Vec3& o) noexcept {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }

    float length_xy() const noexcept { return std::hypot(x, y); }
};

/// Rectangular 2.5D ground footprint (feet to above-knees) plus Z elevation interval.
struct FootprintBox {
    Vec3 origin{};     // Center X, center ground Y, base Z
    float half_w = 0.0f;
    float half_d = 0.0f;
    float height = 1.0f;

    constexpr float min_x() const noexcept { return origin.x - half_w; }
    constexpr float max_x() const noexcept { return origin.x + half_w; }
    constexpr float min_y() const noexcept { return origin.y - half_d; }
    constexpr float max_y() const noexcept { return origin.y + half_d; }
    constexpr float min_z() const noexcept { return origin.z; }
    constexpr float max_z() const noexcept { return origin.z + height; }

    /// True if two entities are vertically aligned along the road depth (Y-axis)
    /// and therefore able to hit each other with horizontal gunfire/melee.
    constexpr bool aligned_in_depth(const FootprintBox& other) const noexcept {
        return min_y() <= other.max_y() && max_y() >= other.min_y();
    }

    /// True if a horizontal shot from `this` (shooter) passes across `target`'s head region
    /// (target stands slightly lower on the road so the rifle barrel aligns with their head).
    constexpr bool aligned_for_headshot(const FootprintBox& target) const noexcept {
        const float dy = target.origin.y - origin.y;
        const float body_limit = half_d + target.half_d;
        return dy > body_limit && dy <= body_limit + 36.0f;
    }

    /// True if Z intervals intersect (false if one entity leaps cleanly above the other).
    constexpr bool overlaps_elevation(const FootprintBox& other) const noexcept {
        return min_z() < other.max_z() && max_z() > other.min_z();
    }

    /// True if both ground footprints overlap in X, Y, and Z (solid collision).
    constexpr bool collides_with(const FootprintBox& other) const noexcept {
        const bool overlap_x = min_x() < other.max_x() && max_x() > other.min_x();
        const bool overlap_y = min_y() < other.max_y() && max_y() > other.min_y();
        return overlap_x && overlap_y && overlaps_elevation(other);
    }

    /// Foreshortened elliptical ground AoE check (grenades, airstrike, acid puddles).
    bool within_elliptical_aoe(float cx, float cy, float rx, float ry) const noexcept {
        if (rx <= 0.0f || ry <= 0.0f) {
            return false;
        }
        const float dx = (origin.x - cx) / rx;
        const float dy = (origin.y - cy) / ry;
        return (dx * dx + dy * dy) <= 1.0f;
    }
};

/// Wraps an X coordinate seamlessly into [0, map_width) for circular-buffer arenas.
inline float wrap_x(float x, float map_width) noexcept {
    if (map_width <= 0.0f) {
        return x;
    }
    float wrapped = std::fmod(x, map_width);
    if (wrapped < 0.0f) {
        wrapped += map_width;
    }
    return wrapped;
}

/// Shortest signed delta (target - origin) on a circular-buffer map.
inline float wrapped_delta_x(float origin_x, float target_x, float map_width) noexcept {
    float delta = target_x - origin_x;
    if (map_width <= 0.0f) {
        return delta;
    }
    const float half = map_width * 0.5f;
    delta = std::fmod(delta + half, map_width);
    if (delta < 0.0f) {
        delta += map_width;
    }
    return delta - half;
}

} // namespace undying
