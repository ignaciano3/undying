#include "render/SpriteSheet.hpp"

#include <algorithm>
#include <cmath>

namespace undying::client {

namespace {

float default_fps_for_clip(std::string_view name) noexcept {
    if (name == "Idle") return 7.0f;
    if (name == "Walk") return 10.0f;
    if (name == "Run" || name == "Run+attack") return 14.0f;
    if (name == "Shot_1" || name == "Shot_2") return 18.0f;
    if (name == "Attack" || name == "Attack_2" || name == "Attack_3") return 14.0f;
    if (name == "Recharge") return 11.0f;
    if (name == "Grenade" || name == "Explosion" || name == "Smoke") return 13.0f;
    if (name == "Jump") return 11.0f;
    if (name == "Hurt") return 14.0f;
    if (name == "Dead") return 9.0f;
    return 10.0f;
}

} // namespace

bool SpriteAnimationSet::load_directory(TextureCache& cache, const std::filesystem::path& sprite_dir) {
    clips_.clear();
    const std::filesystem::path full_dir = cache.base_path() / sprite_dir;
    if (!std::filesystem::exists(full_dir)) {
        SDL_Log("SpriteAnimationSet directory not found: %s", full_dir.string().c_str());
        return false;
    }

    for (const auto& entry : std::filesystem::directory_iterator(full_dir)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".png") {
            continue;
        }
        const std::string clip_name = entry.path().stem().string();
        const std::filesystem::path rel = sprite_dir / entry.path().filename();
        const TextureEntry* tex = cache.load(rel, SDL_SCALEMODE_NEAREST);
        if (!tex || tex->height <= 0) {
            continue;
        }

        SpriteClip clip;
        clip.texture = tex;
        clip.frame_size = tex->height;
        clip.frame_count = std::max(1, tex->width / tex->height);
        clip.default_fps = default_fps_for_clip(clip_name);
        clips_[clip_name] = clip;
    }
    return !clips_.empty();
}

const SpriteClip* SpriteAnimationSet::find(std::string_view clip_name) const noexcept {
    const auto it = clips_.find(std::string(clip_name));
    return it == clips_.end() ? nullptr : &it->second;
}

const SpriteClip* SpriteAnimationSet::find_or_fallback(std::string_view clip_name,
                                                       std::string_view fallback) const noexcept {
    if (const auto* clip = find(clip_name)) {
        return clip;
    }
    if (const auto* fb = find(fallback)) {
        return fb;
    }
    return clips_.empty() ? nullptr : &clips_.begin()->second;
}

void AnimationPlayer::play(std::string_view clip_name, bool loop, float fps_override, bool restart) {
    if (!restart && clip_name_ == clip_name && loop_ == loop) {
        fps_override_ = fps_override;
        return;
    }
    clip_name_ = std::string(clip_name);
    loop_ = loop;
    fps_override_ = fps_override;
    timer_ = 0.0f;
    frame_index_ = 0;
    finished_ = false;
}

void AnimationPlayer::update(float dt, const SpriteAnimationSet& set) {
    const SpriteClip* clip = set.find_or_fallback(clip_name_);
    if (!clip || clip->frame_count <= 1) {
        frame_index_ = 0;
        finished_ = !loop_;
        return;
    }

    const float fps = fps_override_ > 0.0f ? fps_override_ : clip->default_fps;
    timer_ += dt * fps;

    if (loop_) {
        const float wrapped = std::fmod(timer_, static_cast<float>(clip->frame_count));
        frame_index_ = std::clamp(static_cast<int>(wrapped), 0, clip->frame_count - 1);
        finished_ = false;
    } else {
        const int idx = static_cast<int>(timer_);
        if (idx >= clip->frame_count) {
            frame_index_ = clip->frame_count - 1;
            finished_ = true;
        } else {
            frame_index_ = std::max(0, idx);
            finished_ = false;
        }
    }
}

} // namespace undying::client
