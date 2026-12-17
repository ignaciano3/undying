#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3_mixer/SDL_mixer.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <enet/enet.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <yaml-cpp/yaml.h>

#include "audio/AudioManager.hpp"
#include "content/ContentRegistry.hpp"
#include "net/MultiplayerScene.hpp"
#include "net/NetworkClient.hpp"
#include "render/Renderer25D.hpp"
#include "render/SpriteSheet.hpp"
#include "render/TextureCache.hpp"
#include "sandbox/SandboxScene.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

enum class AppScreen : std::uint8_t {
    MainMenu = 0,
    OfflineSandbox,
    MatchBrowser,
    LobbyRoom,
    InMatch,
};

struct ClientApp {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    bool enet_ready = false;
    bool ttf_ready = false;
    bool mix_ready = false;
    bool imgui_ready = false;
    std::uint64_t last_ticks_ns = 0;

    undying::ContentRegistry registry;
    undying::client::AudioManager audio;
    undying::client::NetworkClient net;
    std::unique_ptr<undying::client::TextureCache> textures;
    std::unique_ptr<undying::client::Renderer25D> renderer_25d;
    std::unique_ptr<undying::client::SandboxScene> sandbox;
    std::unique_ptr<undying::client::MultiplayerScene> multiplayer;

    AppScreen screen = AppScreen::MainMenu;
    undying::client::Camera25D menu_camera{};
    struct MenuDecorZombie {
        std::string enemy_id;
        float rel_x = 0.0f;
        float y = 960.0f;
        float world_vel_x = 0.0f;
        float base_scale = 2.0f;
        bool facing_right = true;
        undying::client::AnimationPlayer anim;
    };
    std::unordered_map<std::string, undying::client::SpriteAnimationSet> menu_enemy_sprites;
    std::vector<MenuDecorZombie> menu_zombies;
    std::string init_error;

    // UI form state
    std::array<char, 64> player_name_buf{"Survivor"};
    std::array<char, 128> server_host_buf{"127.0.0.1"};
    int server_port = 7777;
    int create_mode_idx = 0;
    int create_map_idx = 0;
    int selected_soldier_idx = 0;
    int create_seed = 0;
    int join_match_id_input = 1001;
    bool lobby_ready = false;
    bool show_leaderboards = false;
    std::uint32_t entered_match_id = 0;
};

std::filesystem::path resolve_base_path() {
    if (const char* base = SDL_GetBasePath()) {
        return std::filesystem::path(base);
    }
    return std::filesystem::current_path();
}

void copy_str_to_buf(char* dst, std::size_t dst_size, const std::string& src) {
    if (dst_size == 0) return;
    std::snprintf(dst, dst_size, "%s", src.c_str());
}

void init_menu_backdrop_zombies(ClientApp& app) {
    app.menu_enemy_sprites.clear();
    app.menu_zombies.clear();
    if (!app.textures || app.registry.enemies().empty()) return;

    for (const auto& edef : app.registry.enemies()) {
        undying::client::SpriteAnimationSet set;
        set.load_directory(*app.textures, edef.sprite_dir);
        app.menu_enemy_sprites.emplace(edef.id, std::move(set));
    }

    float road_min = 905.0f;
    float road_max = 1055.0f;
    if (!app.registry.maps().empty()) {
        road_min = app.registry.maps().front().road_y_min;
        road_max = app.registry.maps().front().road_y_max;
    }
    const float road_span = std::max(20.0f, road_max - road_min);

    struct Preset {
        const char* id;
        float rel_x;
        float y_frac;
        float vel_x;
        const char* clip;
        float fps;
        float phase_offset;
    };
    const Preset presets[] = {
        {"zombie", 120.0f, 0.22f, -34.0f, "Walk", 8.0f, 0.10f},
        {"zombie", 340.0f, 0.78f, 58.0f, "Walk", 8.5f, 0.45f},
        {"zombie", 520.0f, 0.42f, -26.0f, "Walk", 7.5f, 0.80f},
        {"jumper", 760.0f, 0.65f, 88.0f, "Run", 10.5f, 0.25f},
        {"zombie", 980.0f, 0.18f, -42.0f, "Walk", 8.0f, 0.60f},
        {"witch", 1180.0f, 0.34f, 0.0f, "Idle", 6.5f, 0.15f},
        {"zombie", 1360.0f, 0.86f, -30.0f, "Walk", 7.8f, 0.55f},
        {"spear", 1560.0f, 0.50f, -38.0f, "Walk", 8.2f, 0.35f},
        {"zombie", 1740.0f, 0.28f, 64.0f, "Walk", 9.0f, 0.90f},
        {"venom", 1920.0f, 0.72f, -28.0f, "Walk", 7.5f, 0.20f},
        {"zombie", 2060.0f, 0.56f, -46.0f, "Walk", 8.5f, 0.70f},
    };

    const std::string fallback_id = app.registry.enemies().front().id;
    for (const auto& p : presets) {
        const std::string eid = app.menu_enemy_sprites.contains(p.id) ? std::string(p.id) : fallback_id;
        auto it = app.menu_enemy_sprites.find(eid);
        if (it == app.menu_enemy_sprites.end()) continue;

        const auto* idle = it->second.find_or_fallback("Idle");
        ClientApp::MenuDecorZombie z;
        z.enemy_id = eid;
        z.rel_x = p.rel_x;
        z.y = road_min + 10.0f + (road_span - 18.0f) * p.y_frac;
        z.world_vel_x = p.vel_x;
        z.facing_right = (p.vel_x > 0.0f);
        z.base_scale = (idle && idle->frame_size <= 96) ? 2.15f : 2.0f;
        z.anim.play(p.clip, true, p.fps, true);
        z.anim.update(p.phase_offset, it->second);
        app.menu_zombies.push_back(std::move(z));
    }
}

void restore_menu_backdrop(ClientApp& app) {
    if (!app.renderer_25d || app.registry.maps().empty()) return;
    app.renderer_25d->set_map(app.registry.maps().front(), app.registry.gameplay_config());
    app.renderer_25d->set_mood_pale_blend(0.35f);
    app.renderer_25d->set_debug_overlay(false);
    app.menu_camera.map_width = app.registry.maps().front().width;
    app.menu_camera.circular_wrap = true;
}

void render_menu_backdrop(ClientApp& app, float dt) {
    if (!app.renderer_25d) return;
    constexpr float kMenuCamSpeed = 45.0f;
    const float clamped_dt = std::min(dt, 0.1f);
    app.renderer_25d->update_ambient(clamped_dt);
    app.menu_camera.x += kMenuCamSpeed * clamped_dt;
    if (app.menu_camera.x > 1920.0f) {
        app.menu_camera.x -= 1920.0f;
    }

    app.renderer_25d->begin_frame(app.menu_camera);
    for (auto& z : app.menu_zombies) {
        // Move relative to the scrolling camera so zombie feet track the road without sliding
        z.rel_x += (z.world_vel_x - kMenuCamSpeed) * clamped_dt;
        if (z.rel_x < -180.0f) {
            z.rel_x += 2280.0f;
        } else if (z.rel_x > 2100.0f) {
            z.rel_x -= 2280.0f;
        }

        auto it = app.menu_enemy_sprites.find(z.enemy_id);
        if (it == app.menu_enemy_sprites.end()) continue;
        z.anim.update(clamped_dt, it->second);
        const auto* clip = it->second.find_or_fallback(z.anim.current_clip(), "Idle");
        if (!clip) continue;

        const undying::Vec3 world_pos{app.menu_camera.x + z.rel_x, z.y, 0.0f};
        app.renderer_25d->submit_sprite({clip, z.anim.current_frame(), world_pos, z.base_scale, 12.0f,
                                         z.facing_right, true, 30.0f, 10.0f, 0.0f, SDL_Color{225, 228, 236, 255}});
    }
    app.renderer_25d->end_frame();
}

void draw_main_menu_ui(ClientApp& app) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.90f);
    ImGui::Begin("UNDYING — Main Menu", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    ImGui::TextDisabled("2.5D Cooperative Survival Shooter | Manifest 0x%016llx",
                        static_cast<unsigned long long>(app.registry.manifest_hash()));
    ImGui::Separator();

    ImGui::InputText("Nickname", app.player_name_buf.data(), app.player_name_buf.size());
    ImGui::InputText("Server Host", app.server_host_buf.data(), app.server_host_buf.size());
    ImGui::InputInt("Server Port", &app.server_port);
    if (app.server_port < 1) app.server_port = 1;
    if (app.server_port > 65535) app.server_port = 65535;

    if (!app.net.last_error().empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", app.net.last_error().c_str());
    }

    ImGui::Spacing();
    const bool busy = (app.net.state() == undying::client::ConnectionState::Connecting ||
                       app.net.state() == undying::client::ConnectionState::Handshaking);

    if (busy) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "Connecting & verifying manifest...");
        if (ImGui::Button("Cancel", ImVec2(-1.0f, 36.0f))) {
            app.net.disconnect();
        }
    } else {
        if (ImGui::Button("Connect to Multiplayer Server", ImVec2(-1.0f, 40.0f))) {
            app.net.connect(app.server_host_buf.data(), static_cast<std::uint16_t>(app.server_port),
                            app.registry.manifest_hash(), app.player_name_buf.data());
        }
        ImGui::Spacing();
        if (ImGui::Button("Play Offline 2.5D Sandbox", ImVec2(-1.0f, 36.0f))) {
            app.sandbox->initialize();
            app.screen = AppScreen::OfflineSandbox;
        }
    }

    ImGui::Separator();
    bool muted = app.audio.muted();
    if (ImGui::Checkbox("Mute Music", &muted)) {
        app.audio.set_muted(muted);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("| ESC: Quit");

    ImGui::End();
}

void draw_match_browser_ui(ClientApp& app) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(720.0f, 520.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("UNDYING — Multiplayer Server Browser", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    ImGui::Text("Connected as %s (Player #%u)  |  Ping: %u ms", app.player_name_buf.data(), app.net.player_id(),
                app.net.ping_ms());
    ImGui::SameLine(ImGui::GetWindowWidth() - 120.0f);
    if (ImGui::Button("Disconnect", ImVec2(104.0f, 0.0f))) {
        app.net.disconnect();
        app.screen = AppScreen::MainMenu;
        ImGui::End();
        return;
    }

    if (!app.net.last_error().empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", app.net.last_error().c_str());
    }

    const std::string default_soldier_id =
        app.registry.soldiers().empty() ? std::string("idf") : app.registry.soldiers().front().id;

    ImGui::SeparatorText("Create a New Match");
    const char* mode_names[] = {"Clear the Zone", "Survival", "Campaign"};
    ImGui::Combo("Game Mode", &app.create_mode_idx, mode_names, 3);

    if (!app.registry.maps().empty()) {
        const auto& cur_map = app.registry.maps()[static_cast<std::size_t>(app.create_map_idx)];
        if (ImGui::BeginCombo("Map", cur_map.display_name.c_str())) {
            for (std::size_t i = 0; i < app.registry.maps().size(); ++i) {
                if (ImGui::Selectable(app.registry.maps()[i].display_name.c_str(),
                                      static_cast<int>(i) == app.create_map_idx)) {
                    app.create_map_idx = static_cast<int>(i);
                }
            }
            ImGui::EndCombo();
        }
    }

    ImGui::InputInt("Seed (0 = random)", &app.create_seed);
    if (ImGui::Button("Create Match", ImVec2(200.0f, 34.0f))) {
        app.net.clear_error();
        const std::string map_id =
            app.registry.maps().empty() ? "" : app.registry.maps()[static_cast<std::size_t>(app.create_map_idx)].id;
        app.net.create_match(static_cast<undying::net::GameMode>(app.create_mode_idx), map_id,
                             static_cast<std::uint32_t>(std::max(0, app.create_seed)), default_soldier_id);
    }

    ImGui::SeparatorText("Join Existing Match");
    ImGui::SetNextItemWidth(160.0f);
    ImGui::InputInt("Match ID", &app.join_match_id_input);
    ImGui::SameLine();
    if (ImGui::Button("Join by ID", ImVec2(120.0f, 0.0f))) {
        app.net.clear_error();
        app.net.join_match(static_cast<std::uint32_t>(std::max(0, app.join_match_id_input)), default_soldier_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh List", ImVec2(120.0f, 0.0f))) {
        app.net.request_match_list();
    }
    ImGui::SameLine();
    if (ImGui::Button("Leaderboards", ImVec2(140.0f, 0.0f))) {
        app.net.request_leaderboards();
        app.show_leaderboards = true;
    }

    ImGui::Spacing();
    if (ImGui::BeginTable("MatchesTable", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Match ID");
        ImGui::TableSetupColumn("Mode");
        ImGui::TableSetupColumn("Map");
        ImGui::TableSetupColumn("Players");
        ImGui::TableSetupColumn("Action");
        ImGui::TableHeadersRow();

        for (const auto& m : app.net.match_list()) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("#%u", m.match_id);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(std::string(undying::net::game_mode_name(m.mode)).c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(m.map_id.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::Text("%u / %u%s", m.player_count, m.max_players, m.in_progress ? " (In Game)" : "");
            ImGui::TableSetColumnIndex(4);
            ImGui::PushID(static_cast<int>(m.match_id));
            if (m.in_progress) {
                ImGui::TextDisabled("Started");
            } else if (ImGui::SmallButton("Join")) {
                app.net.clear_error();
                app.net.join_match(m.match_id, default_soldier_id);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::End();

    if (app.show_leaderboards) {
        ImGui::SetNextWindowSize(ImVec2(800.0f, 390.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Persistent Leaderboards", &app.show_leaderboards)) {
            if (const auto& lb = app.net.leaderboards()) {
                auto draw_mode_panel = [](const char* id_prefix, const char* subtitle, const char* time_title,
                                          const char* empty_msg, const undying::net::ModeLeaderboards& mlb) {
                    ImGui::TextDisabled("%s", subtitle);
                    ImGui::Spacing();
                    if (mlb.top_time.empty() && mlb.top_kills.empty() && mlb.top_bullets.empty()) {
                        ImGui::TextDisabled("%s", empty_msg);
                        return;
                    }
                    auto draw_board = [id_prefix](const char* title,
                                                  const std::vector<undying::net::LeaderboardEntry>& list, int kind) {
                        ImGui::TextUnformatted(title);
                        const std::string table_id = std::string(id_prefix) + "_" + title;
                        if (ImGui::BeginTable(table_id.c_str(), 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
                            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 24.0f);
                            ImGui::TableSetupColumn("Squad");
                            ImGui::TableSetupColumn(kind == 0 ? "Time" : (kind == 1 ? "Kills" : "Bullets"),
                                                    ImGuiTableColumnFlags_WidthFixed, 68.0f);
                            ImGui::TableHeadersRow();
                            for (std::size_t i = 0; i < list.size(); ++i) {
                                ImGui::TableNextRow();
                                ImGui::TableSetColumnIndex(0);
                                ImGui::Text("%zu", i + 1);
                                ImGui::TableSetColumnIndex(1);
                                ImGui::TextUnformatted(list[i].squad_names.c_str());
                                ImGui::TableSetColumnIndex(2);
                                if (kind == 0) ImGui::Text("%.1fs", list[i].elapsed_sec);
                                else if (kind == 1) ImGui::Text("%u", list[i].kills);
                                else ImGui::Text("%u", list[i].bullets_fired);
                            }
                            ImGui::EndTable();
                        }
                    };
                    const std::string grid_id = std::string(id_prefix) + "_Grid";
                    if (ImGui::BeginTable(grid_id.c_str(), 3)) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        draw_board(time_title, mlb.top_time, 0);
                        ImGui::TableSetColumnIndex(1);
                        draw_board("Top Infected Killed", mlb.top_kills, 1);
                        ImGui::TableSetColumnIndex(2);
                        draw_board("Top Bullets Fired", mlb.top_bullets, 2);
                        ImGui::EndTable();
                    }
                };

                if (ImGui::BeginTabBar("LeaderboardModeTabs")) {
                    if (ImGui::BeginTabItem("Survival")) {
                        draw_mode_panel("Surv",
                                        "Endless horde mode — longest survival time ranks #1.",
                                        "Longest Survival",
                                        "No Survival runs recorded yet.",
                                        lb->survival);
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Clear the Zone (Wins)")) {
                        draw_mode_panel("CTZ",
                                        "Victorious clears only — fastest completion time ranks #1.",
                                        "Fastest Clear",
                                        "No victorious Clear the Zone runs yet. Clear all waves to qualify!",
                                        lb->clear_the_zone);
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Campaign (Wins)")) {
                        draw_mode_panel("Camp",
                                        "Successful extractions only — fastest extraction time ranks #1.",
                                        "Fastest Extraction",
                                        "No victorious Campaign runs yet. Survive extraction to qualify!",
                                        lb->campaign);
                        ImGui::EndTabItem();
                    }
                    ImGui::EndTabBar();
                }
            } else {
                ImGui::TextDisabled("Loading leaderboards from server...");
            }
        }
        ImGui::End();
    }
}

void draw_lobby_room_ui(ClientApp& app) {
    const auto& lobby_opt = app.net.lobby_state();
    if (!lobby_opt) {
        app.screen = AppScreen::MatchBrowser;
        return;
    }
    const auto& lobby = *lobby_opt;

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(640.0f, 440.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("UNDYING — Match Lobby", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.55f, 1.0f), "Match ID: #%u   (Share this ID with teammates!)",
                       lobby.match_id);
    ImGui::Text("Mode: %s  |  Map: %s  |  Seed: %u", std::string(undying::net::game_mode_name(lobby.mode)).c_str(),
                lobby.map_id.c_str(), lobby.seed);

    if (!app.net.last_error().empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", app.net.last_error().c_str());
    }

    ImGui::SeparatorText("Squad Roster");
    if (ImGui::BeginTable("SquadTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Player");
        ImGui::TableSetupColumn("Soldier Class");
        ImGui::TableSetupColumn("Status");
        ImGui::TableHeadersRow();

        for (const auto& p : lobby.players) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("%s%s%s", p.name.c_str(), p.player_id == lobby.host_player_id ? " [HOST]" : "",
                        p.player_id == app.net.player_id() ? " (You)" : "");
            ImGui::TableSetColumnIndex(1);
            const auto* sdef = app.registry.find_soldier(p.soldier_id);
            ImGui::TextUnformatted(sdef ? sdef->display_name.c_str() : p.soldier_id.c_str());
            ImGui::TableSetColumnIndex(2);
            if (p.ready) {
                ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f), "READY");
            } else {
                ImGui::TextDisabled("Waiting");
            }
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    if (!app.registry.soldiers().empty()) {
        const auto& cur_s = app.registry.soldiers()[static_cast<std::size_t>(app.selected_soldier_idx)];
        if (ImGui::BeginCombo("Your Soldier Class", cur_s.display_name.c_str())) {
            for (std::size_t i = 0; i < app.registry.soldiers().size(); ++i) {
                if (ImGui::Selectable(app.registry.soldiers()[i].display_name.c_str(),
                                      static_cast<int>(i) == app.selected_soldier_idx)) {
                    app.selected_soldier_idx = static_cast<int>(i);
                    app.net.update_lobby(app.registry.soldiers()[i].id, app.lobby_ready, false);
                }
            }
            ImGui::EndCombo();
        }
    }

    const std::string cur_soldier_id =
        app.registry.soldiers().empty()
            ? std::string("idf")
            : app.registry.soldiers()[static_cast<std::size_t>(app.selected_soldier_idx)].id;

    if (ImGui::Button(app.lobby_ready ? "Unready" : "Ready Up", ImVec2(160.0f, 36.0f))) {
        app.lobby_ready = !app.lobby_ready;
        app.net.update_lobby(cur_soldier_id, app.lobby_ready, false);
    }

    bool all_ready = !lobby.players.empty();
    for (const auto& p : lobby.players) {
        if (!p.ready) {
            all_ready = false;
            break;
        }
    }

    if (lobby.host_player_id == app.net.player_id()) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!all_ready);
        if (ImGui::Button("Start Match", ImVec2(180.0f, 36.0f))) {
            app.net.clear_error();
            app.net.update_lobby(cur_soldier_id, app.lobby_ready, true);
        }
        ImGui::EndDisabled();
    }

    ImGui::SameLine();
    if (ImGui::Button("Leave Lobby", ImVec2(140.0f, 36.0f))) {
        app.lobby_ready = false;
        app.net.leave_match();
        app.net.request_match_list();
        app.screen = AppScreen::MatchBrowser;
    }

    if (!all_ready) {
        ImGui::Spacing();
        ImGui::TextDisabled("All players must click Ready Up before the host can start.");
    }

    ImGui::End();
}

} // namespace

SDL_AppResult SDL_AppInit(void** appstate, int /*argc*/, char* /*argv*/[]) {
    auto* app = new ClientApp();
    *appstate = app; // SDL_AppQuit always runs on exit/failure and tears down initialized subsystems

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    if (!TTF_Init()) {
        SDL_Log("TTF_Init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    app->ttf_ready = true;

    if (!MIX_Init()) {
        SDL_Log("MIX_Init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    app->mix_ready = true;

    if (enet_initialize() != 0) {
        SDL_Log("enet_initialize failed");
        return SDL_APP_FAILURE;
    }
    app->enet_ready = true;

    const std::filesystem::path base_path = resolve_base_path();
    int win_w = 1920;
    int win_h = 1080;
    bool fullscreen = false;
    bool vsync = true;
    const std::filesystem::path client_cfg_path = base_path / "config" / "client.yaml";
    if (std::filesystem::exists(client_cfg_path)) {
        try {
            const YAML::Node cfg = YAML::LoadFile(client_cfg_path.string());
            if (cfg["window_width"]) win_w = cfg["window_width"].as<int>();
            if (cfg["window_height"]) win_h = cfg["window_height"].as<int>();
            if (cfg["fullscreen"]) fullscreen = cfg["fullscreen"].as<bool>();
            if (cfg["vsync"]) vsync = cfg["vsync"].as<bool>();
            if (cfg["last_server_host"]) {
                copy_str_to_buf(app->server_host_buf.data(), app->server_host_buf.size(),
                                cfg["last_server_host"].as<std::string>());
            }
            if (cfg["last_server_port"]) app->server_port = cfg["last_server_port"].as<int>();
            if (cfg["player_name"]) {
                copy_str_to_buf(app->player_name_buf.data(), app->player_name_buf.size(),
                                cfg["player_name"].as<std::string>());
            }
        } catch (const std::exception& ex) {
            SDL_Log("Failed to read client.yaml, using defaults: %s", ex.what());
        }
    }

    SDL_WindowFlags win_flags = SDL_WINDOW_RESIZABLE;
    if (fullscreen) {
        win_flags |= SDL_WINDOW_FULLSCREEN;
    }

    if (!SDL_CreateWindowAndRenderer("Undying", win_w, win_h, win_flags, &app->window, &app->renderer)) {
        SDL_Log("SDL_CreateWindowAndRenderer failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    SDL_SetRenderVSync(app->renderer, vsync ? 1 : 0);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplSDL3_InitForSDLRenderer(app->window, app->renderer);
    ImGui_ImplSDLRenderer3_Init(app->renderer);
    app->imgui_ready = true;

    try {
        app->registry.load_from_directory(base_path / "config");
        app->audio.initialize(app->registry.audio_config(), base_path);
        app->audio.play_playlist("menu");
        app->textures = std::make_unique<undying::client::TextureCache>(app->renderer, base_path);
        app->renderer_25d = std::make_unique<undying::client::Renderer25D>(app->renderer, *app->textures);
        if (!app->registry.maps().empty()) {
            restore_menu_backdrop(*app);
        }
        init_menu_backdrop_zombies(*app);
        app->sandbox = std::make_unique<undying::client::SandboxScene>(
            app->registry, *app->textures, *app->renderer_25d, app->audio);
        app->multiplayer = std::make_unique<undying::client::MultiplayerScene>(
            app->registry, *app->textures, *app->renderer_25d, app->audio, app->net);
    } catch (const std::exception& ex) {
        app->init_error = ex.what();
        SDL_Log("Client initialization error: %s", ex.what());
    }

    app->last_ticks_ns = SDL_GetTicksNS();
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    auto* app = static_cast<ClientApp*>(appstate);
    if (app && app->imgui_ready) {
        ImGui_ImplSDL3_ProcessEvent(event);
    }
    if (event->type == SDL_EVENT_QUIT) {
        return SDL_APP_SUCCESS;
    }
    if (event->type == SDL_EVENT_KEY_DOWN && event->key.key == SDLK_ESCAPE) {
        if (app && app->screen == AppScreen::OfflineSandbox) {
            app->screen = AppScreen::MainMenu;
            restore_menu_backdrop(*app);
            app->audio.play_playlist("menu");
            return SDL_APP_CONTINUE;
        }
        if (app && app->screen == AppScreen::MainMenu) {
            return SDL_APP_SUCCESS;
        }
    }
    if (app) {
        if (app->screen == AppScreen::OfflineSandbox && app->sandbox) {
            app->sandbox->handle_event(*event);
        } else if (app->screen == AppScreen::InMatch && app->multiplayer) {
            app->multiplayer->handle_event(*event);
        }
    }
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    auto* app = static_cast<ClientApp*>(appstate);
    if (!app) {
        return SDL_APP_FAILURE;
    }

    const std::uint64_t now_ns = SDL_GetTicksNS();
    const float dt = static_cast<float>(now_ns - app->last_ticks_ns) * 1e-9f;
    app->last_ticks_ns = now_ns;

    // Pump network & synchronize app screen with server connection / lobby state
    app->net.poll();

    if (app->screen == AppScreen::MainMenu && app->net.is_connected()) {
        app->screen = AppScreen::MatchBrowser;
    } else if ((app->screen == AppScreen::MatchBrowser || app->screen == AppScreen::LobbyRoom ||
                app->screen == AppScreen::InMatch) &&
               app->net.state() == undying::client::ConnectionState::Disconnected) {
        app->screen = AppScreen::MainMenu;
        app->entered_match_id = 0;
        app->lobby_ready = false;
        restore_menu_backdrop(*app);
        app->audio.play_playlist("menu");
    } else if (app->screen == AppScreen::MatchBrowser && app->net.lobby_state()) {
        app->lobby_ready = false;
        app->screen = AppScreen::LobbyRoom;
    } else if (app->screen == AppScreen::LobbyRoom && app->net.lobby_state() && app->net.lobby_state()->started) {
        if (app->entered_match_id != app->net.lobby_state()->match_id) {
            app->entered_match_id = app->net.lobby_state()->match_id;
            app->multiplayer->enter_match(*app->net.lobby_state());
        }
        app->screen = AppScreen::InMatch;
    }

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    bool wants_leave_match = false;
    if (!app->init_error.empty()) {
        ImGui::Begin("Initialization Error");
        ImGui::TextWrapped("%s", app->init_error.c_str());
        ImGui::End();
    } else {
        switch (app->screen) {
            case AppScreen::MainMenu:
                draw_main_menu_ui(*app);
                break;
            case AppScreen::MatchBrowser:
                draw_match_browser_ui(*app);
                break;
            case AppScreen::LobbyRoom:
                draw_lobby_room_ui(*app);
                break;
            case AppScreen::OfflineSandbox:
                app->sandbox->update(dt);
                app->sandbox->render_imgui();
                break;
            case AppScreen::InMatch:
                app->multiplayer->update(dt);
                app->multiplayer->render_imgui(wants_leave_match);
                break;
        }
    }

    if (wants_leave_match) {
        app->net.leave_match();
        app->net.request_match_list();
        app->entered_match_id = 0;
        app->lobby_ready = false;
        app->screen = AppScreen::MatchBrowser;
        restore_menu_backdrop(*app);
        app->audio.play_playlist("menu");
    }

    ImGui::Render();

    SDL_SetRenderDrawColor(app->renderer, 10, 10, 14, 255);
    SDL_RenderClear(app->renderer);

    if (app->init_error.empty()) {
        if (app->screen == AppScreen::OfflineSandbox && app->sandbox) {
            app->sandbox->render();
        } else if (app->screen == AppScreen::InMatch && app->multiplayer) {
            app->multiplayer->render();
        } else {
            render_menu_backdrop(*app, dt);
        }
    }

    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), app->renderer);
    SDL_RenderPresent(app->renderer);

    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult /*result*/) {
    std::unique_ptr<ClientApp> app(static_cast<ClientApp*>(appstate));
    if (!app) {
        return;
    }

    app->net.disconnect();
    app->multiplayer.reset();
    app->sandbox.reset();
    app->menu_zombies.clear();
    app->menu_enemy_sprites.clear();
    app->renderer_25d.reset();
    app->textures.reset();
    app->audio.shutdown();

    if (app->imgui_ready) {
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }
    if (app->renderer) {
        SDL_DestroyRenderer(app->renderer);
        app->renderer = nullptr;
    }
    if (app->window) {
        SDL_DestroyWindow(app->window);
        app->window = nullptr;
    }
    if (app->enet_ready) {
        enet_deinitialize();
    }
    if (app->mix_ready) {
        MIX_Quit();
    }
    if (app->ttf_ready) {
        TTF_Quit();
    }
}
