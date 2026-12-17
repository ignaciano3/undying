#pragma once

#include "render/TextureCache.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace undying::client {

struct SpriteClip {
    const TextureEntry* texture = nullptr;
    int frame_size = 128;
    int frame_count = 1;
    float default_fps = 10.0f;
};

/// Loads all horizontal square-frame sprite sheets in a character directory
/// (e.g. media/characters/IDF/*.png) automatically without hardcoding animations.
class SpriteAnimationSet {
public:
    bool load_directory(TextureCache& cache, const std::filesystem::path& sprite_dir);

    const SpriteClip* find(std::string_view clip_name) const noexcept;
    const SpriteClip* find_or_fallback(std::string_view clip_name, std::string_view fallback = "Idle") const noexcept;

private:
    std::unordered_map<std::string, SpriteClip> clips_;
};

/// Stateful animation playback helper supporting looping & one-shot clips.
class AnimationPlayer {
public:
    void play(std::string_view clip_name, bool loop = true, float fps_override = 0.0f, bool restart = false);
    void update(float dt, const SpriteAnimationSet& set);

    const std::string& current_clip() const noexcept { return clip_name_; }
    int current_frame() const noexcept { return frame_index_; }
    bool finished() const noexcept { return finished_; }
    bool is_looping() const noexcept { return loop_; }

private:
    std::string clip_name_ = "Idle";
    float timer_ = 0.0f;
    float fps_override_ = 0.0f;
    int frame_index_ = 0;
    bool loop_ = true;
    bool finished_ = false;
};

} // namespace undying::client
