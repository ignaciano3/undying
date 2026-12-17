#pragma once

#include "audio/AudioManager.hpp"
#include "content/ContentRegistry.hpp"
#include "net/NetworkClient.hpp"
#include "render/Renderer25D.hpp"
#include "render/SpriteSheet.hpp"
#include "render/TextureCache.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace undying::client {

/// Renders an active networked match by interpolating authoritative server
/// snapshots onto Renderer25D and streaming player inputs to the server.
class MultiplayerScene {
public:
    MultiplayerScene(const ContentRegistry& registry, TextureCache& textures, Renderer25D& renderer,
                     AudioManager& audio, NetworkClient& net);

    void enter_match(const net::LobbyStateMsg& lobby);
    void handle_event(const SDL_Event& event);
    void update(float dt);
    void render();
    void render_imgui(bool& wants_leave_match);

private:
    struct VisualObstacle {
        ObstaclePlacement def{};
        const TextureEntry* texture = nullptr;
        bool flat_on_ground = true;
    };

    struct VisualEntity {
        net::NetEntityState state{};
        Vec3 visual_pos{};
        AnimationPlayer anim;
        net::NetAnimState last_anim = net::NetAnimState::Idle;
        float base_scale = 2.0f;
        float half_w = 20.0f;
        float half_d = 12.0f;
        float height = 96.0f;
        std::string sprite_dir;
    };

    struct VisualProjectile {
        net::NetProjectileState state{};
        Vec3 visual_pos{};
        bool facing_right = true;
        float age_sec = 0.0f;
    };

    struct TimedVfx {
        Vec3 pos{};
        float radius = 64.0f;
        SDL_Color color{255, 200, 90, 220};
        float remaining = 0.1f;
        float duration = 0.1f;
    };

    struct TimedTracer {
        Vec3 start{};
        Vec3 end{};
        SDL_Color color{255, 235, 160, 220};
        float remaining = 0.08f;
    };

    const SpriteAnimationSet* get_anim_set(const std::string& sprite_dir);
    const TextureEntry* get_hud_icon(const std::string& relative_path);
    void ingest_snapshot(const net::WorldSnapshotMsg& snap);
    void ingest_combat_events();

    const ContentRegistry& registry_;
    TextureCache& textures_;
    Renderer25D& renderer_;
    AudioManager& audio_;
    NetworkClient& net_;

    MapDef active_map_{};
    bool has_active_map_ = false;
    net::GameMode active_mode_ = net::GameMode::ClearTheZone;
    Camera25D camera_{};
    bool camera_initialized_ = false;
    std::uint32_t match_id_ = 0;
    std::uint64_t last_snapshot_counter_ = 0;

    std::uint32_t input_seq_ = 0;
    float input_send_accum_ = 0.0f;
    std::uint16_t pending_edge_flags_ = 0;
    bool charging_throw_ = false;
    float throw_charge_sec_ = 0.0f;
    float pending_throw_charge_ = 0.0f;
    bool show_inspector_ = false;
    bool manual_mood_override_ = false;
    int cheat_enemy_idx_ = 0;
    bool cheat_god_ui_ = false;
    bool cheat_inf_ammo_ui_ = false;

    std::vector<VisualObstacle> obstacles_;
    std::unordered_map<std::uint32_t, VisualEntity> entities_;
    std::unordered_map<std::uint32_t, VisualProjectile> projectiles_;
    std::vector<net::NetHazardZone> hazards_;
    std::vector<net::NetPickupState> pickups_;
    std::unordered_map<std::string, SpriteAnimationSet> anim_sets_;
    std::unordered_map<std::string, const TextureEntry*> hud_icons_;
    std::vector<TimedVfx> glows_;
    std::vector<TimedTracer> tracers_;
};

} // namespace undying::client
