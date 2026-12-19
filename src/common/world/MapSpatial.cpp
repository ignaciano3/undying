#include "world/MapSpatial.hpp"

#include <algorithm>

namespace undying {

float map_delta_x(const MapDef& map, float from_x, float to_x) noexcept {
    return map.circular_wrap ? wrapped_delta_x(from_x, to_x, map.width) : (to_x - from_x);
}

const ObstaclePlacement* find_blocking_obstacle(const MapDef& map, const FootprintBox& box) noexcept {
    for (const auto& obs : map.obstacles) {
        const FootprintBox obs_box{
            Vec3{obs.x, obs.y, 0.0f}, obs.half_w, obs.half_d, obs.blocks_bullets ? 72.0f : 12.0f};
        if (box.collides_with(obs_box)) {
            return &obs;
        }
    }
    return nullptr;
}

bool collides_any_obstacle(const MapDef& map, const FootprintBox& box) noexcept {
    return find_blocking_obstacle(map, box) != nullptr;
}

Vec3 find_clear_spawn(const MapDef& map, Vec3 desired, float half_w, float half_d, float height) noexcept {
    const float min_x = 64.0f;
    const float max_x = std::max(min_x, map.width - 64.0f);
    desired.x = std::clamp(desired.x, min_x, max_x);
    desired.y = std::clamp(desired.y, map.road_y_min, map.road_y_max);

    if (!collides_any_obstacle(map, FootprintBox{desired, half_w + 8.0f, half_d + 6.0f, height})) {
        return desired;
    }

    const bool prefer_up = desired.y > (map.road_y_min + map.road_y_max) * 0.5f;
    for (int step = 1; step <= 16; ++step) {
        const float dx = static_cast<float>(step) * 32.0f;
        const float dy = static_cast<float>(step) * 18.0f;
        const float first_dy = prefer_up ? -dy : dy;
        const float second_dy = -first_dy;
        const Vec3 candidates[] = {
            {desired.x, std::clamp(desired.y + first_dy, map.road_y_min, map.road_y_max), desired.z},
            {desired.x, std::clamp(desired.y + second_dy, map.road_y_min, map.road_y_max), desired.z},
            {std::clamp(desired.x - dx, min_x, max_x), desired.y, desired.z},
            {std::clamp(desired.x + dx, min_x, max_x), desired.y, desired.z},
            {std::clamp(desired.x - dx, min_x, max_x),
             std::clamp(desired.y + first_dy, map.road_y_min, map.road_y_max), desired.z},
            {std::clamp(desired.x + dx, min_x, max_x),
             std::clamp(desired.y + second_dy, map.road_y_min, map.road_y_max), desired.z},
        };
        for (const Vec3& c : candidates) {
            if (!collides_any_obstacle(map, FootprintBox{c, half_w + 8.0f, half_d + 6.0f, height})) {
                return c;
            }
        }
    }
    return desired;
}

MapDef repeat_map_horizontally(const MapDef& base_map, int repeats) {
    if (repeats <= 1) {
        return base_map;
    }

    MapDef out = base_map;
    out.width = base_map.width * static_cast<float>(repeats);
    out.obstacles.clear();
    out.obstacles.reserve(base_map.obstacles.size() * static_cast<std::size_t>(repeats));

    for (int tile = 0; tile < repeats; ++tile) {
        const float tile_offset = static_cast<float>(tile) * base_map.width;
        const bool mirror = (tile % 2 == 1);
        for (ObstaclePlacement obs : base_map.obstacles) {
            obs.x = tile_offset + (mirror ? (base_map.width - obs.x) : obs.x);
            out.obstacles.push_back(std::move(obs));
        }
    }
    return out;
}

} // namespace undying
