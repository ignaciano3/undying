#pragma once

#include "net/Protocol.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace undying::server {

struct SurvivalRanks {
    std::uint32_t rank_time = 0;
    std::uint32_t rank_kills = 0;
    std::uint32_t rank_bullets = 0;
};

/// Persistent YAML storage for per-mode leaderboards:
///   - Survival: all completed runs (longest elapsed_sec = #1, highest kills = #1, highest bullets = #1)
///   - Clear the Zone & Campaign: victorious runs only (fastest elapsed_sec = #1, highest kills = #1, highest bullets = #1)
class LeaderboardStore {
public:
    explicit LeaderboardStore(std::filesystem::path file_path);

    /// Loads existing runs from YAML. Returns false if file was corrupted (starts fresh safely).
    bool load();

    /// Saves runs atomically via temp file + rename.
    bool save() const;

    /// Records a qualifying run, persists to disk, and returns its 1-based ranks within its game mode.
    /// Non-Survival defeats do not qualify and return {0, 0, 0}.
    SurvivalRanks record_run(const net::LeaderboardEntry& entry);

    /// Builds the sorted top-N leaderboards for all 3 game modes.
    net::LeaderboardsMsg build_leaderboards(std::size_t top_n = 10) const;

    std::size_t total_runs() const noexcept { return runs_.size(); }

private:
    static bool qualifies(const net::LeaderboardEntry& entry) noexcept;
    net::ModeLeaderboards build_mode_leaderboards(net::GameMode mode, std::size_t top_n) const;

    std::filesystem::path file_path_;
    std::vector<net::LeaderboardEntry> runs_;
};

} // namespace undying::server
