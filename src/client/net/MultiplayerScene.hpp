#pragma once

#include "audio/AudioManager.hpp"
#include "content/ContentRegistry.hpp"
#include "net/DefeatCinematic.hpp"
#include "net/ExtractionCinematic.hpp"
#include "net/ZoneClearCinematic.hpp"
#include "net/NetworkClient.hpp"
#include "render/Renderer25D.hpp"
#include "render/SceneVisuals.hpp"
#include "render/SpriteSheet.hpp"
#include "render/TextureCache.hpp"
#include "ui/MatchHud.hpp"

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
                     AudioManager& audio, NetworkClient& net, AnimationCache& anims);

    void enter_match(const net::LobbyStateMsg& lobby);
    void handle_event(const SDL_Event& event);
    void update(float dt);
    void render();
    void render_imgui(bool& wants_leave_match);

private:
    struct VisualEntity {
        net::NetEntityState state{};
        Vec3 visual_pos{};
        AnimationPlayer anim;
        net::NetAnimState last_anim = net::NetAnimState::Idle;
        CinematicAnimKind last_cinematic_anim = CinematicAnimKind::Idle;
        ExtractionSoldierAnim last_extract_soldier_anim = ExtractionSoldierAnim::Idle;
        ExtractionEnemyAnim last_extract_enemy_anim = ExtractionEnemyAnim::Idle;
        ZoneClearSoldierAnim last_zone_clear_anim = ZoneClearSoldierAnim::Idle;
        bool cinematic_hidden = false;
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

    void ingest_snapshot(const net::WorldSnapshotMsg& snap);
    void ingest_combat_events();
    void start_defeat_cinematic(const net::WorldSnapshotMsg& snap);
    void start_extraction_cinematic(const net::WorldSnapshotMsg& snap);
    void apply_extraction_events();
    void start_zone_clear_cinematic(const net::WorldSnapshotMsg& snap);
    void apply_zone_clear_events();
    void settle_victory_scene();

    const ContentRegistry& registry_;
    TextureCache& textures_;
    Renderer25D& renderer_;
    AudioManager& audio_;
    NetworkClient& net_;
    AnimationCache& anims_;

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

    ui::MatchHud hud_;
    ui::MatchHudState hud_state_{};

    std::vector<VisualObstacle> obstacles_;
    std::unordered_map<std::uint32_t, VisualEntity> entities_;
    std::unordered_map<std::uint32_t, VisualProjectile> projectiles_;
    std::vector<net::NetHazardZone> hazards_;
    std::vector<net::NetPickupState> pickups_;
    SceneVfx vfx_;
    DefeatCinematic defeat_cinematic_;
    ExtractionCinematic extraction_cinematic_;
    ZoneClearCinematic zone_clear_cinematic_;
    std::uint32_t next_smoke_id_ = 0xF0000000u;
    bool match_over_settled_ = false;
};

} // namespace undying::client
