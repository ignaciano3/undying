#include "render/Camera25D.hpp"

#include <algorithm>
#include <cmath>

namespace undying::client {

float Camera25D::desired_y_for(float target_y) const noexcept {
    if (!vertical_follow_enabled || road_y_max <= road_y_min) {
        return 0.0f;
    }
    const float t = std::clamp((target_y - road_y_min) / (road_y_max - road_y_min), 0.0f, 1.0f);
    const float min_cam_y = std::clamp(road_y_min - 840.0f, -110.0f, 0.0f);
    constexpr float kBottomEdgeClearance = 20.0f;
    const float max_cam_y = std::max(0.0f, road_y_max - (kVirtualHeight - kBottomEdgeClearance));
    return min_cam_y + (max_cam_y - min_cam_y) * t;
}

void Camera25D::follow(float target_x, float dt) {
    float desired_x = target_x - kVirtualWidth * 0.5f;
    if (!circular_wrap) {
        const float max_cam_x = std::max(0.0f, map_width - kVirtualWidth);
        desired_x = std::clamp(desired_x, 0.0f, max_cam_x);
    }
    const float t = 1.0f - std::exp(-7.5f * std::max(0.0f, dt));
    x += (desired_x - x) * t;
    if (!circular_wrap) {
        const float max_cam_x = std::max(0.0f, map_width - kVirtualWidth);
        x = std::clamp(x, 0.0f, max_cam_x);
    }
}

void Camera25D::follow(float target_x, float target_y, float dt) {
    follow(target_x, dt);
    const float desired_y = desired_y_for(target_y);
    const float ty = 1.0f - std::exp(-6.0f * std::max(0.0f, dt));
    y += (desired_y - y) * ty;
}

void Camera25D::add_trauma(float amount, float max_trauma) {
    if (amount <= 0.0f) {
        return;
    }
    const float cap = std::clamp(max_trauma, 0.0f, 1.0f);
    if (cap <= 0.0f || trauma >= cap) {
        return;
    }
    const float headroom_ratio = (cap - trauma) / cap;
    trauma = std::min(cap, trauma + amount * headroom_ratio);
}

void Camera25D::update_shake(float dt) {
    shake_time += dt;
    trauma = std::max(0.0f, trauma - dt * 2.6f);
    const float shake = trauma * trauma;
    shake_offset_x = std::sin(shake_time * 53.0f) * 18.0f * shake;
    shake_offset_y = std::cos(shake_time * 47.0f) * 12.0f * shake;
}

} // namespace undying::client
