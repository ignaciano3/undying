#pragma once

#include "math/Vec3.hpp"

#include <algorithm>
#include <cmath>

namespace undying {

struct DepthBand {
    float road_y_min = 760.0f;
    float road_y_max = 1060.0f;
    float min_scale = 0.74f;
    float max_scale = 1.08f;

    /// Normalized depth t in [0, 1] across the walkable road band (0 = far curb, 1 = foreground).
    constexpr float normalized_depth(float y) const noexcept {
        if (road_y_max <= road_y_min) {
            return 0.5f;
        }
        return std::clamp((y - road_y_min) / (road_y_max - road_y_min), 0.0f, 1.0f);
    }

    /// Subtle perspective scale factor for entities standing at ground depth `y`.
    constexpr float depth_scale(float y) const noexcept {
        const float t = normalized_depth(y);
        return min_scale + (max_scale - min_scale) * t;
    }

    /// Ground contact shadow shrinks slightly as an entity rises in Z elevation.
    static float shadow_height_scale(float z) noexcept {
        const float clamped_z = std::max(0.0f, z);
        return std::clamp(1.0f / (1.0f + clamped_z * 0.0045f), 0.35f, 1.0f);
    }

    /// Ground contact shadow fades slightly as an entity rises in Z elevation.
    static float shadow_height_alpha(float z) noexcept {
        const float clamped_z = std::max(0.0f, z);
        return std::clamp(1.0f - clamped_z * 0.0028f, 0.22f, 1.0f);
    }
};

struct ScreenPoint {
    float x = 0.0f;
    float y = 0.0f;
};

/// Projects world (x, y, z) into 1920x1080 virtual viewport coordinates.
constexpr ScreenPoint project_world_to_virtual(const Vec3& world, float camera_x, float camera_y = 0.0f) noexcept {
    return {world.x - camera_x, world.y - world.z - camera_y};
}

} // namespace undying
