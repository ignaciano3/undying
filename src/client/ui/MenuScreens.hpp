#pragma once

#include "audio/AudioManager.hpp"
#include "content/ContentRegistry.hpp"
#include "net/NetworkClient.hpp"
#include "render/Renderer25D.hpp"
#include "render/SceneVisuals.hpp"
#include "ui/MenuBackdrop.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace undying::client::ui {

enum class AppScreen : std::uint8_t {
    MainMenu = 0,
    OfflineSandbox,
    MatchBrowser,
    LobbyRoom,
    InMatch,
    CreateMatch,
};

struct MenuState {
    std::array<char, 64> player_name_buf{"Survivor"};
    std::array<char, 128> server_host_buf{"127.0.0.1"};
    int server_port = 7777;
    int create_mode_idx = 0;
    int create_map_idx = 0;
    int create_difficulty_idx = 1;
    int selected_soldier_idx = 0;
    int bot_soldier_idx = 0;
    int create_seed = 0;
    int join_match_id_input = 1001;
    bool lobby_ready = false;
    bool show_leaderboards = false;
    bool hosting_local_server = false;
    std::string local_server_ip;
    std::uint16_t local_server_port = 0;
    std::string local_host_error;
};

struct MenuContext {
    const ContentRegistry& registry;
    AudioManager& audio;
    NetworkClient& net;
    Renderer25D& renderer;
    AnimationCache& anims;
    MenuBackdrop& backdrop;
    AppScreen& screen;
    MenuState& state;
    bool enter_sandbox_requested = false;
    bool host_local_requested = false;
};

void draw_main_menu_ui(MenuContext& ctx);
void draw_match_browser_ui(MenuContext& ctx);
void draw_create_match_ui(MenuContext& ctx);
void draw_lobby_room_ui(MenuContext& ctx);

} // namespace undying::client::ui
