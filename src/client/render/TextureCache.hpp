#pragma once

#include <SDL3/SDL.h>

#include <filesystem>
#include <string>
#include <unordered_map>

namespace undying::client {

struct TextureEntry {
    SDL_Texture* texture = nullptr;
    int width = 0;
    int height = 0;
    float anchor_x = 0.5f;         // Horizontal normalized ground-contact center (0..1)
    float base_width_ratio = 1.0f; // Ratio of ground-contact width to full trimmed width
};

/// Owns all loaded SDL_Textures for the renderer, with pixel-art nearest filtering,
/// optional alpha-bounds auto-trimming (for full-canvas obstacle PNGs), and
/// procedural soft shadow & radial glow textures.
class TextureCache {
public:
    TextureCache(SDL_Renderer* renderer, std::filesystem::path base_path);
    ~TextureCache();

    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;
    TextureCache(TextureCache&&) = delete;
    TextureCache& operator=(TextureCache&&) = delete;

    /// Loads a PNG relative to base_path (cached by path).
    const TextureEntry* load(const std::filesystem::path& relative_path,
                             SDL_ScaleMode scale_mode = SDL_SCALEMODE_NEAREST);

    /// Loads a PNG and trims transparent margins so full-canvas prop PNGs (e.g. crater1.png)
    /// become tight, placeable world sprites.
    const TextureEntry* load_trimmed(const std::filesystem::path& relative_path,
                                     SDL_ScaleMode scale_mode = SDL_SCALEMODE_NEAREST);

    /// Procedural soft elliptical ground contact shadow (alpha-blended).
    const TextureEntry* shadow_texture();

    /// Procedural soft radial glow (additive-blended for muzzle flashes / explosions).
    const TextureEntry* glow_texture();

    const std::filesystem::path& base_path() const noexcept { return base_path_; }

private:
    SDL_Renderer* renderer_ = nullptr;
    std::filesystem::path base_path_;
    std::unordered_map<std::string, TextureEntry> cache_;
    TextureEntry shadow_{};
    TextureEntry glow_{};
};

} // namespace undying::client
