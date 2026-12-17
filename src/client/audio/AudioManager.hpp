#pragma once

#include "content/ContentTypes.hpp"

#include <SDL3_mixer/SDL_mixer.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace undying::client {

/// Data-driven SDL3_mixer audio controller:
/// - Plays music tracks from YAML playlists (menu, map, calm/horde/finale)
/// - Manages SFX pool with strict voice limiting and per-event cooldown throttling
class AudioManager {
public:
    AudioManager() = default;
    ~AudioManager();

    AudioManager(const AudioManager&) = delete;
    AudioManager& operator=(const AudioManager&) = delete;
    AudioManager(AudioManager&&) = delete;
    AudioManager& operator=(AudioManager&&) = delete;

    bool initialize(const AudioConfig& config, std::filesystem::path base_path);
    void shutdown();

    void play_playlist(std::string_view playlist_id);
    void play_sfx(std::string_view sfx_id, float gain = 1.0f);

    void set_master_volume(float volume);
    void set_music_volume(float volume);
    void set_sfx_volume(float volume);
    void set_muted(bool muted);

    float master_volume() const noexcept { return master_volume_; }
    float music_volume() const noexcept { return music_volume_; }
    float sfx_volume() const noexcept { return sfx_volume_; }
    bool muted() const noexcept { return muted_; }
    const std::string& active_playlist() const noexcept { return active_playlist_; }
    const std::string& active_track_path() const noexcept { return active_track_path_; }

private:
    void apply_gains();
    MIX_Audio* load_audio_cached(const std::filesystem::path& relative_path, bool predecode);

    AudioConfig config_{};
    std::filesystem::path base_path_;
    MIX_Mixer* mixer_ = nullptr;
    MIX_Track* music_track_ = nullptr;
    std::vector<MIX_Track*> sfx_pool_;
    std::unordered_map<std::string, MIX_Audio*> audio_cache_;
    std::unordered_map<std::string, std::uint64_t> last_sfx_played_ms_;

    std::string active_playlist_;
    std::string active_track_path_;
    float master_volume_ = 0.8f;
    float music_volume_ = 0.55f;
    float sfx_volume_ = 0.9f;
    bool muted_ = false;
};

} // namespace undying::client
