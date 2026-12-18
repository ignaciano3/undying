#pragma once

namespace undying::client {

inline constexpr float kVirtualWidth = 1920.0f;
inline constexpr float kVirtualHeight = 1080.0f;

struct Camera25D {
    float x = 0.0f;
    float y = 0.0f;
    float map_width = 2880.0f;
    float road_y_min = 760.0f;
    float road_y_max = 1060.0f;
    bool circular_wrap = false;
    bool vertical_follow_enabled = true;

    float trauma = 0.0f;
    float shake_time = 0.0f;
    float shake_offset_x = 0.0f;
    float shake_offset_y = 0.0f;

    float desired_y_for(float target_y) const noexcept;
    void follow(float target_x, float dt);
    void follow(float target_x, float target_y, float dt);
    void add_trauma(float amount, float max_trauma = 1.0f);
    void update_shake(float dt);
};

} // namespace undying::client
