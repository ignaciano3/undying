#include "LeaderboardStore.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <fstream>
#include <iostream>

namespace undying::server {

namespace {

net::GameMode parse_mode_string(const std::string& s) {
    if (s == "Clear the Zone" || s == "clear_the_zone") return net::GameMode::ClearTheZone;
    if (s == "Campaign" || s == "campaign") return net::GameMode::Campaign;
    return net::GameMode::Survival;
}

net::GameMode infer_legacy_mode(const std::string& squad_names) {
    if (squad_names.find("[Clear the Zone]") != std::string::npos) return net::GameMode::ClearTheZone;
    if (squad_names.find("[Campaign]") != std::string::npos) return net::GameMode::Campaign;
    return net::GameMode::Survival;
}

} // namespace

LeaderboardStore::LeaderboardStore(std::filesystem::path file_path) : file_path_(std::move(file_path)) {}

bool LeaderboardStore::qualifies(const net::LeaderboardEntry& entry) noexcept {
    // Survival is endless (no victory condition); Clear the Zone and Campaign require finishing the level.
    return entry.mode == net::GameMode::Survival || entry.victory;
}

bool LeaderboardStore::load() {
    runs_.clear();
    if (!std::filesystem::exists(file_path_)) {
        return true;
    }

    try {
        const YAML::Node root = YAML::LoadFile(file_path_.string());
        if (!root || !root["runs"] || !root["runs"].IsSequence()) {
            return false;
        }
        for (const auto& node : root["runs"]) {
            if (!node.IsMap()) continue;
            net::LeaderboardEntry e;
            e.squad_names = node["squad_names"] ? node["squad_names"].as<std::string>() : "Unknown";
            e.mode = node["mode"] ? parse_mode_string(node["mode"].as<std::string>())
                                  : infer_legacy_mode(e.squad_names);
            e.victory = node["victory"] ? node["victory"].as<bool>() : false;
            e.elapsed_sec = node["elapsed_sec"] ? node["elapsed_sec"].as<float>() : 0.0f;
            e.kills = node["kills"] ? node["kills"].as<std::uint32_t>() : 0U;
            e.bullets_fired = node["bullets_fired"] ? node["bullets_fired"].as<std::uint32_t>() : 0U;
            e.seed = node["seed"] ? node["seed"].as<std::uint32_t>() : 0U;
            if (qualifies(e)) {
                runs_.push_back(std::move(e));
            }
        }
        return true;
    } catch (const std::exception& ex) {
        std::cerr << "[LeaderboardStore] Failed to load '" << file_path_ << "': " << ex.what() << "\n";
        runs_.clear();
        return false;
    }
}

bool LeaderboardStore::save() const {
    try {
        if (file_path_.has_parent_path()) {
            std::filesystem::create_directories(file_path_.parent_path());
        }

        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "runs" << YAML::Value << YAML::BeginSeq;
        for (const auto& r : runs_) {
            out << YAML::BeginMap;
            out << YAML::Key << "squad_names" << YAML::Value << r.squad_names;
            out << YAML::Key << "mode" << YAML::Value << std::string(net::game_mode_name(r.mode));
            out << YAML::Key << "victory" << YAML::Value << r.victory;
            out << YAML::Key << "elapsed_sec" << YAML::Value << r.elapsed_sec;
            out << YAML::Key << "kills" << YAML::Value << r.kills;
            out << YAML::Key << "bullets_fired" << YAML::Value << r.bullets_fired;
            out << YAML::Key << "seed" << YAML::Value << r.seed;
            out << YAML::EndMap;
        }
        out << YAML::EndSeq;
        out << YAML::EndMap;

        std::filesystem::path tmp_path = file_path_;
        tmp_path += ".tmp";
        {
            std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
            if (!ofs) return false;
            ofs << out.c_str() << "\n";
        }
        std::filesystem::rename(tmp_path, file_path_);
        return true;
    } catch (const std::exception& ex) {
        std::cerr << "[LeaderboardStore] Failed to save '" << file_path_ << "': " << ex.what() << "\n";
        return false;
    }
}

SurvivalRanks LeaderboardStore::record_run(const net::LeaderboardEntry& entry) {
    if (!qualifies(entry)) {
        return SurvivalRanks{0, 0, 0};
    }

    runs_.push_back(entry);
    save();

    const bool longest_time_wins = (entry.mode == net::GameMode::Survival);
    SurvivalRanks ranks{1, 1, 1};
    for (std::size_t i = 0; i + 1 < runs_.size(); ++i) {
        const auto& other = runs_[i];
        if (other.mode != entry.mode || !qualifies(other)) continue;
        if (longest_time_wins) {
            if (other.elapsed_sec > entry.elapsed_sec) ++ranks.rank_time;
        } else {
            if (other.elapsed_sec < entry.elapsed_sec) ++ranks.rank_time;
        }
        if (other.kills > entry.kills) ++ranks.rank_kills;
        if (other.bullets_fired > entry.bullets_fired) ++ranks.rank_bullets;
    }
    return ranks;
}

net::ModeLeaderboards LeaderboardStore::build_mode_leaderboards(net::GameMode mode, std::size_t top_n) const {
    net::ModeLeaderboards out;
    std::vector<net::LeaderboardEntry> filtered;
    for (const auto& r : runs_) {
        if (r.mode == mode && qualifies(r)) {
            filtered.push_back(r);
        }
    }

    const std::size_t limit = std::min(top_n, filtered.size());
    auto make_sorted = [&](auto comp) {
        std::vector<net::LeaderboardEntry> copy = filtered;
        std::stable_sort(copy.begin(), copy.end(), comp);
        copy.resize(limit);
        return copy;
    };

    const bool longest_time_wins = (mode == net::GameMode::Survival);
    out.top_time = make_sorted([longest_time_wins](const auto& a, const auto& b) {
        if (a.elapsed_sec != b.elapsed_sec) {
            return longest_time_wins ? (a.elapsed_sec > b.elapsed_sec) : (a.elapsed_sec < b.elapsed_sec);
        }
        return a.kills > b.kills;
    });
    out.top_kills = make_sorted([longest_time_wins](const auto& a, const auto& b) {
        if (a.kills != b.kills) return a.kills > b.kills;
        return longest_time_wins ? (a.elapsed_sec > b.elapsed_sec) : (a.elapsed_sec < b.elapsed_sec);
    });
    out.top_bullets = make_sorted([](const auto& a, const auto& b) {
        if (a.bullets_fired != b.bullets_fired) return a.bullets_fired > b.bullets_fired;
        return a.kills > b.kills;
    });
    return out;
}

net::LeaderboardsMsg LeaderboardStore::build_leaderboards(std::size_t top_n) const {
    net::LeaderboardsMsg msg;
    msg.survival = build_mode_leaderboards(net::GameMode::Survival, top_n);
    msg.clear_the_zone = build_mode_leaderboards(net::GameMode::ClearTheZone, top_n);
    msg.campaign = build_mode_leaderboards(net::GameMode::Campaign, top_n);
    return msg;
}

} // namespace undying::server
