#pragma once

#include "content/ContentRegistry.hpp"
#include "content/ContentTypes.hpp"
#include "math/Vec3.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace undying {

struct CampaignChunkSpan {
    std::string chunk_id;
    std::string role;
    float start_x = 0.0f;
    float end_x = 0.0f;
};

struct GeneratedCampaign {
    std::uint32_t seed = 0;
    MapDef stitched_map{};
    std::vector<CampaignChunkSpan> spans;
    std::vector<Vec3> loot_anchors;
    float extraction_trigger_x = 0.0f;
    float extraction_holdout_sec = 22.0f;
};

inline constexpr int kDefaultCampaignMiddleChunks = 5;

/// Deterministically stitches modular YAML ChunkDefs from ContentRegistry into
/// a linear Campaign map: Start Safe Room -> N Middle Chunks -> Extraction Finale.
class CampaignGenerator {
public:
    static GeneratedCampaign generate(const ContentRegistry& registry, const MapDef& base_theme_map,
                                      std::uint32_t seed, int middle_chunk_count = kDefaultCampaignMiddleChunks);
};

} // namespace undying
