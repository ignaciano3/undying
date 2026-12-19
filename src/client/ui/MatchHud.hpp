#pragma once

#include "audio/AudioManager.hpp"
#include "content/ContentRegistry.hpp"
#include "math/Vec3.hpp"
#include "net/NetworkClient.hpp"
#include "render/Renderer25D.hpp"
#include "render/TextureCache.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace undying::client::ui {

struct HudSoldierView {
    const net::NetEntityState* state = nullptr;
    Vec3 visual_pos{};
};

struct MatchHudState {
    bool show_inspector = false;
    bool manual_mood_override = false;
    int cheat_enemy_idx = 0;
    bool cheat_god_ui = false;
    bool cheat_inf_ammo_ui = false;

    void reset_for_match() noexcept {
        manual_mood_override = false;
        cheat_god_ui = false;
        cheat_inf_ammo_ui = false;
    }
};

/// Renders the in-match ImGui HUD, pause menu, match-over summary, and F1 developer tools.
class MatchHud {
public:
    void clear_cache();

    void render(const ContentRegistry& registry, TextureCache& textures, Renderer25D& renderer, AudioManager& audio,
                NetworkClient& net, Camera25D& camera, std::uint32_t match_id, net::GameMode active_mode,
                const std::vector<HudSoldierView>& soldiers, bool charging_throw, float throw_charge_sec,
                MatchHudState& state, bool& wants_leave_match, float endgame_cinematic_elapsed = -1.0f);

private:
    const TextureEntry* get_icon(TextureCache& textures, const std::string& relative_path);

    std::unordered_map<std::string, const TextureEntry*> hud_icons_;
};

} // namespace undying::client::ui
