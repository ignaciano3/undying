#include "audio/AudioManager.hpp"

#include <SDL3/SDL.h>

#include <algorithm>

namespace undying::client {

AudioManager::~AudioManager() {
    shutdown();
}

bool AudioManager::initialize(const AudioConfig& config, std::filesystem::path base_path) {
    shutdown();
    config_ = config;
    base_path_ = std::move(base_path);
    master_volume_ = std::clamp(config_.master_volume, 0.0f, 1.0f);
    music_volume_ = std::clamp(config_.music_volume, 0.0f, 1.0f);
    sfx_volume_ = std::clamp(config_.sfx_volume, 0.0f, 1.0f);

    mixer_ = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (!mixer_) {
        SDL_Log("AudioManager: MIX_CreateMixerDevice failed (audio disabled): %s", SDL_GetError());
        return false;
    }

    music_track_ = MIX_CreateTrack(mixer_);
    const int pool_size = std::clamp(config_.max_simultaneous_sfx, 4, 64);
    sfx_pool_.reserve(static_cast<std::size_t>(pool_size));
    for (int i = 0; i < pool_size; ++i) {
        if (MIX_Track* t = MIX_CreateTrack(mixer_)) {
            sfx_pool_.push_back(t);
        }
    }

    apply_gains();
    return true;
}

void AudioManager::shutdown() {
    for (MIX_Track* t : sfx_pool_) {
        if (t) {
            MIX_DestroyTrack(t);
        }
    }
    sfx_pool_.clear();

    if (music_track_) {
        MIX_DestroyTrack(music_track_);
        music_track_ = nullptr;
    }

    for (auto& [_, audio] : audio_cache_) {
        if (audio) {
            MIX_DestroyAudio(audio);
        }
    }
    audio_cache_.clear();
    last_sfx_played_ms_.clear();

    if (mixer_) {
        MIX_DestroyMixer(mixer_);
        mixer_ = nullptr;
    }

    active_playlist_.clear();
    active_track_path_.clear();
}

MIX_Audio* AudioManager::load_audio_cached(const std::filesystem::path& relative_path, bool predecode) {
    if (!mixer_) {
        return nullptr;
    }
    const std::string key = relative_path.generic_string();
    if (auto it = audio_cache_.find(key); it != audio_cache_.end()) {
        return it->second;
    }

    const std::filesystem::path full_path = base_path_ / relative_path;
    if (!std::filesystem::exists(full_path)) {
        SDL_Log("AudioManager: file not found: %s", full_path.string().c_str());
        return nullptr;
    }

    MIX_Audio* audio = MIX_LoadAudio(mixer_, full_path.string().c_str(), predecode);
    if (!audio) {
        SDL_Log("AudioManager: MIX_LoadAudio failed for '%s': %s", full_path.string().c_str(), SDL_GetError());
        return nullptr;
    }

    audio_cache_[key] = audio;
    return audio;
}

void AudioManager::play_playlist(std::string_view playlist_id) {
    if (!mixer_ || !music_track_) {
        return;
    }

    auto it = config_.playlists.find(std::string(playlist_id));
    if (it == config_.playlists.end() || it->second.tracks.empty()) {
        it = config_.playlists.find("default");
    }
    if (it == config_.playlists.end() || it->second.tracks.empty()) {
        return;
    }

    const std::string& next_track = it->second.tracks.front();
    active_playlist_ = it->first;
    if (next_track == active_track_path_ && MIX_TrackPlaying(music_track_)) {
        return;
    }

    MIX_Audio* audio = load_audio_cached(next_track, false);
    if (!audio) {
        return;
    }

    MIX_SetTrackAudio(music_track_, audio);
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, MIX_PROP_PLAY_LOOPS_NUMBER, -1);
    MIX_PlayTrack(music_track_, props);
    SDL_DestroyProperties(props);

    active_track_path_ = next_track;
    apply_gains();
}

void AudioManager::play_sfx(std::string_view sfx_id, float gain) {
    if (!mixer_ || sfx_id.empty()) {
        return;
    }
    const auto path_it = config_.sfx_files.find(std::string(sfx_id));
    if (path_it == config_.sfx_files.end() || path_it->second.empty()) {
        return;
    }

    // Per-SFX cooldown throttling to avoid audio saturation during dense hordes
    const std::uint64_t now_ms = SDL_GetTicks();
    const auto cooldown_ms = static_cast<std::uint64_t>(config_.default_sfx_cooldown_sec * 1000.0f);
    if (auto last_it = last_sfx_played_ms_.find(path_it->first); last_it != last_sfx_played_ms_.end()) {
        if (now_ms - last_it->second < cooldown_ms) {
            return;
        }
    }

    // Find an idle track from the voice-limited pool
    MIX_Track* free_track = nullptr;
    for (MIX_Track* t : sfx_pool_) {
        if (!MIX_TrackPlaying(t)) {
            free_track = t;
            break;
        }
    }
    if (!free_track) {
        return; // Voice limit reached; drop gracefully to prevent clipping
    }

    MIX_Audio* audio = load_audio_cached(path_it->second, true);
    if (!audio) {
        return;
    }

    MIX_SetTrackAudio(free_track, audio);
    MIX_SetTrackGain(free_track, std::clamp(sfx_volume_ * gain, 0.0f, 1.0f));
    MIX_PlayTrack(free_track, 0);
    last_sfx_played_ms_[path_it->first] = now_ms;
}

void AudioManager::set_master_volume(float volume) {
    master_volume_ = std::clamp(volume, 0.0f, 1.0f);
    apply_gains();
}

void AudioManager::set_music_volume(float volume) {
    music_volume_ = std::clamp(volume, 0.0f, 1.0f);
    apply_gains();
}

void AudioManager::set_sfx_volume(float volume) {
    sfx_volume_ = std::clamp(volume, 0.0f, 1.0f);
    apply_gains();
}

void AudioManager::set_muted(bool muted) {
    muted_ = muted;
    apply_gains();
}

void AudioManager::apply_gains() {
    if (!mixer_) {
        return;
    }
    MIX_SetMixerGain(mixer_, muted_ ? 0.0f : master_volume_);
    if (music_track_) {
        MIX_SetTrackGain(music_track_, music_volume_);
    }
}

} // namespace undying::client
