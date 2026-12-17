#include "world/CampaignGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace undying {

GeneratedCampaign CampaignGenerator::generate(const ContentRegistry& registry, const MapDef& base_theme_map,
                                              std::uint32_t seed, int middle_chunk_count) {
    GeneratedCampaign out;
    out.seed = seed == 0 ? 1337U : seed;
    out.stitched_map = base_theme_map;
    out.stitched_map.circular_wrap = false;
    out.stitched_map.obstacles.clear();

    const ChunkDef* start_chunk = nullptr;
    const ChunkDef* finale_chunk = nullptr;
    std::vector<const ChunkDef*> middle_pool;
    std::vector<const ChunkDef*> street_pool;
    std::vector<const ChunkDef*> chokepoint_pool;

    for (const auto& c : registry.chunks()) {
        if (c.role == "safe_room_start" && !start_chunk) {
            start_chunk = &c;
        } else if (c.role == "extraction_finale" && !finale_chunk) {
            finale_chunk = &c;
        } else if (c.role == "street" || c.role == "chokepoint") {
            middle_pool.push_back(&c);
            if (c.role == "chokepoint") {
                chokepoint_pool.push_back(&c);
            } else {
                street_pool.push_back(&c);
            }
        }
    }

    if (middle_pool.empty() && !registry.chunks().empty()) {
        middle_pool.push_back(&registry.chunks().front());
    }

    std::mt19937 rng(out.seed);
    std::vector<const ChunkDef*> sequence;
    if (start_chunk) {
        sequence.push_back(start_chunk);
    }

    const int mid_n = std::clamp(middle_chunk_count, 1, 8);
    if (!middle_pool.empty()) {
        int chokepoint_target = 0;
        if (!chokepoint_pool.empty()) {
            chokepoint_target = std::clamp(
                static_cast<int>(std::lround(mid_n * (base_theme_map.threat.spawn_mult - 1.0f))), 0, mid_n);
        }
        const auto& street_source = street_pool.empty() ? middle_pool : street_pool;
        std::uniform_int_distribution<std::size_t> street_dist(0, street_source.size() - 1);
        std::uniform_int_distribution<std::size_t> choke_dist(0, (chokepoint_pool.empty() ? middle_pool : chokepoint_pool).size() - 1);
        const auto& choke_source = chokepoint_pool.empty() ? middle_pool : chokepoint_pool;
        std::vector<const ChunkDef*> middles;
        for (int i = 0; i < mid_n; ++i) {
            middles.push_back(street_source[street_dist(rng)]);
        }
        for (int i = 0; i < chokepoint_target; ++i) {
            if (!chokepoint_pool.empty()) {
                middles[static_cast<std::size_t>(i)] = choke_source[choke_dist(rng)];
            }
        }
        std::shuffle(middles.begin(), middles.end(), rng);
        sequence.insert(sequence.end(), middles.begin(), middles.end());
    }

    if (finale_chunk) {
        sequence.push_back(finale_chunk);
    }

    // Fallback if no chunks are defined at all
    if (sequence.empty()) {
        out.stitched_map.width = std::max(3840.0f, base_theme_map.width);
        out.stitched_map.obstacles = base_theme_map.obstacles;
        out.extraction_trigger_x = out.stitched_map.width - 420.0f;
        return out;
    }

    float cursor_x = 0.0f;
    const float road_min = base_theme_map.road_y_min;
    const float road_max = base_theme_map.road_y_max;
    const float road_span = std::max(20.0f, road_max - road_min);

    for (const ChunkDef* chunk : sequence) {
        const float start_x = cursor_x;
        const float end_x = cursor_x + chunk->width;
        out.spans.push_back({chunk->id, chunk->role, start_x, end_x});

        // Copy chunk obstacles shifted by cursor_x (keep obstacle art compatible with base theme if possible)
        for (ObstaclePlacement obs : chunk->obstacles) {
            obs.x += start_x;
            obs.y = std::clamp(obs.y, road_min + 14.0f, road_max - 14.0f);
            // Map obstacle art to match base theme's available textures cleanly
            if (!base_theme_map.obstacles.empty()) {
                const auto& theme_obs =
                    base_theme_map.obstacles[out.stitched_map.obstacles.size() % base_theme_map.obstacles.size()];
                obs.kind = theme_obs.kind;
                obs.blocks_bullets = theme_obs.blocks_bullets;
            }
            out.stitched_map.obstacles.push_back(std::move(obs));
        }

        // Generate deterministic loot anchors inside this chunk
        const int anchors = std::max(0, chunk->loot_anchor_count);
        for (int a = 0; a < anchors; ++a) {
            const float frac_x = static_cast<float>(a + 1) / static_cast<float>(anchors + 1);
            const float lx = start_x + chunk->width * frac_x;
            std::uniform_real_distribution<float> y_dist(0.18f, 0.82f);
            const float ly = road_min + road_span * y_dist(rng);
            out.loot_anchors.push_back({lx, ly, 0.0f});
        }

        cursor_x = end_x;
    }

    out.stitched_map.width = cursor_x;
    out.extraction_trigger_x = std::max(600.0f, cursor_x - 420.0f);
    return out;
}

} // namespace undying
