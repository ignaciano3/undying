#include "render/TextureCache.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace undying::client {

TextureCache::TextureCache(SDL_Renderer* renderer, std::filesystem::path base_path)
    : renderer_(renderer), base_path_(std::move(base_path)) {}

TextureCache::~TextureCache() {
    for (auto& [_, entry] : cache_) {
        if (entry.texture) {
            SDL_DestroyTexture(entry.texture);
        }
    }
    if (shadow_.texture) {
        SDL_DestroyTexture(shadow_.texture);
    }
    if (glow_.texture) {
        SDL_DestroyTexture(glow_.texture);
    }
}

const TextureEntry* TextureCache::load(const std::filesystem::path& relative_path, SDL_ScaleMode scale_mode) {
    const std::string key = "raw:" + relative_path.generic_string();
    if (auto it = cache_.find(key); it != cache_.end()) {
        return &it->second;
    }

    const std::filesystem::path full_path = base_path_ / relative_path;
    SDL_Surface* surface = SDL_LoadPNG(full_path.string().c_str());
    if (!surface) {
        SDL_Log("TextureCache::load failed for '%s': %s", full_path.string().c_str(), SDL_GetError());
        return nullptr;
    }

    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer_, surface);
    const int w = surface->w;
    const int h = surface->h;
    SDL_DestroySurface(surface);

    if (!tex) {
        SDL_Log("SDL_CreateTextureFromSurface failed for '%s': %s", full_path.string().c_str(), SDL_GetError());
        return nullptr;
    }

    SDL_SetTextureScaleMode(tex, scale_mode);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);

    auto [it, _] = cache_.emplace(key, TextureEntry{tex, w, h});
    return &it->second;
}

const TextureEntry* TextureCache::load_trimmed(const std::filesystem::path& relative_path, SDL_ScaleMode scale_mode) {
    const std::string key = "trim:" + relative_path.generic_string();
    if (auto it = cache_.find(key); it != cache_.end()) {
        return &it->second;
    }

    const std::filesystem::path full_path = base_path_ / relative_path;
    SDL_Surface* loaded = SDL_LoadPNG(full_path.string().c_str());
    if (!loaded) {
        SDL_Log("TextureCache::load_trimmed failed for '%s': %s", full_path.string().c_str(), SDL_GetError());
        return nullptr;
    }

    SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(loaded);
    if (!rgba) {
        SDL_Log("SDL_ConvertSurface failed for '%s': %s", full_path.string().c_str(), SDL_GetError());
        return nullptr;
    }

    int min_x = rgba->w;
    int min_y = rgba->h;
    int max_x = -1;
    int max_y = -1;

    const auto* pixels = static_cast<const std::uint8_t*>(rgba->pixels);
    for (int y = 0; y < rgba->h; ++y) {
        const auto* row = pixels + y * rgba->pitch;
        for (int x = 0; x < rgba->w; ++x) {
            if (row[x * 4 + 3] > 8) {
                min_x = std::min(min_x, x);
                min_y = std::min(min_y, y);
                max_x = std::max(max_x, x);
                max_y = std::max(max_y, y);
            }
        }
    }

    SDL_Surface* final_surface = rgba;
    SDL_Surface* cropped = nullptr;
    float anchor_x = 0.5f;
    float base_width_ratio = 1.0f;

    if (max_x >= min_x && max_y >= min_y) {
        const SDL_Rect crop{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};

        // Measure the bottom 25% of opaque pixels to find the true ground-contact center & width
        // (fixes asymmetric props like leaning tire stacks or ruins).
        int base_min_x = max_x;
        int base_max_x = min_x;
        const int base_y_start = max_y - std::max(1, crop.h / 4);
        for (int y = base_y_start; y <= max_y; ++y) {
            const auto* row = pixels + y * rgba->pitch;
            for (int x = min_x; x <= max_x; ++x) {
                if (row[x * 4 + 3] > 8) {
                    base_min_x = std::min(base_min_x, x);
                    base_max_x = std::max(base_max_x, x);
                }
            }
        }
        if (base_max_x >= base_min_x && crop.w > 0) {
            const float base_center = (static_cast<float>(base_min_x + base_max_x) * 0.5f) - static_cast<float>(min_x);
            anchor_x = std::clamp(base_center / static_cast<float>(crop.w), 0.05f, 0.95f);
            base_width_ratio =
                std::clamp(static_cast<float>(base_max_x - base_min_x + 1) / static_cast<float>(crop.w), 0.1f, 1.0f);
        }

        cropped = SDL_CreateSurface(crop.w, crop.h, SDL_PIXELFORMAT_RGBA32);
        if (cropped && SDL_BlitSurface(rgba, &crop, cropped, nullptr)) {
            final_surface = cropped;
        }
    }

    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer_, final_surface);
    const int w = final_surface->w;
    const int h = final_surface->h;
    if (cropped) {
        SDL_DestroySurface(cropped);
    }
    SDL_DestroySurface(rgba);

    if (!tex) {
        SDL_Log("SDL_CreateTextureFromSurface failed for trimmed '%s': %s", full_path.string().c_str(), SDL_GetError());
        return nullptr;
    }

    SDL_SetTextureScaleMode(tex, scale_mode);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);

    auto [it, _] = cache_.emplace(key, TextureEntry{tex, w, h, anchor_x, base_width_ratio});
    return &it->second;
}

const TextureEntry* TextureCache::shadow_texture() {
    if (shadow_.texture) {
        return &shadow_;
    }

    constexpr int kW = 128;
    constexpr int kH = 64;
    SDL_Surface* surface = SDL_CreateSurface(kW, kH, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        return nullptr;
    }

    auto* pixels = static_cast<std::uint8_t*>(surface->pixels);
    const float cx = (kW - 1) * 0.5f;
    const float cy = (kH - 1) * 0.5f;
    for (int y = 0; y < kH; ++y) {
        auto* row = pixels + y * surface->pitch;
        for (int x = 0; x < kW; ++x) {
            const float dx = (static_cast<float>(x) - cx) / cx;
            const float dy = (static_cast<float>(y) - cy) / cy;
            const float r = std::hypot(dx, dy);
            const float falloff = std::clamp(1.0f - r, 0.0f, 1.0f);
            const float smooth = falloff * falloff * (3.0f - 2.0f * falloff);
            row[x * 4 + 0] = 0;
            row[x * 4 + 1] = 0;
            row[x * 4 + 2] = 0;
            row[x * 4 + 3] = static_cast<std::uint8_t>(smooth * 175.0f);
        }
    }

    shadow_.texture = SDL_CreateTextureFromSurface(renderer_, surface);
    shadow_.width = kW;
    shadow_.height = kH;
    SDL_DestroySurface(surface);
    if (shadow_.texture) {
        SDL_SetTextureScaleMode(shadow_.texture, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(shadow_.texture, SDL_BLENDMODE_BLEND);
    }
    return &shadow_;
}

const TextureEntry* TextureCache::glow_texture() {
    if (glow_.texture) {
        return &glow_;
    }

    constexpr int kSize = 96;
    SDL_Surface* surface = SDL_CreateSurface(kSize, kSize, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        return nullptr;
    }

    auto* pixels = static_cast<std::uint8_t*>(surface->pixels);
    const float c = (kSize - 1) * 0.5f;
    for (int y = 0; y < kSize; ++y) {
        auto* row = pixels + y * surface->pitch;
        for (int x = 0; x < kSize; ++x) {
            const float r = std::hypot((static_cast<float>(x) - c) / c, (static_cast<float>(y) - c) / c);
            const float falloff = std::clamp(1.0f - r, 0.0f, 1.0f);
            const float intensity = falloff * falloff;
            row[x * 4 + 0] = 255;
            row[x * 4 + 1] = 255;
            row[x * 4 + 2] = 255;
            row[x * 4 + 3] = static_cast<std::uint8_t>(intensity * 255.0f);
        }
    }

    glow_.texture = SDL_CreateTextureFromSurface(renderer_, surface);
    glow_.width = kSize;
    glow_.height = kSize;
    SDL_DestroySurface(surface);
    if (glow_.texture) {
        SDL_SetTextureScaleMode(glow_.texture, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(glow_.texture, SDL_BLENDMODE_ADD);
    }
    return &glow_;
}

} // namespace undying::client
