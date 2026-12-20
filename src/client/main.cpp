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

#include "GameServer.hpp"
#include "audio/AudioManager.hpp"
#include "content/ContentRegistry.hpp"
#include "net/LocalIp.hpp"
#include "net/MultiplayerScene.hpp"
#include "net/NetworkClient.hpp"
#include "render/Renderer25D.hpp"
#include "render/SceneVisuals.hpp"
#include "render/TextureCache.hpp"
#include "sandbox/SandboxScene.hpp"
#include "ui/MenuBackdrop.hpp"
#include "ui/MenuScreens.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

namespace {

using undying::client::ui::AppScreen;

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
    std::filesystem::path pref_path;
    std::string imgui_ini_path;
    std::unique_ptr<undying::server::GameServer> local_server;
    bool auto_open_create_match = false;
    std::unique_ptr<undying::client::TextureCache> textures;
    std::unique_ptr<undying::client::AnimationCache> anim_cache;
    std::unique_ptr<undying::client::Renderer25D> renderer_25d;
    std::unique_ptr<undying::client::SandboxScene> sandbox;
    std::unique_ptr<undying::client::MultiplayerScene> multiplayer;

    AppScreen screen = AppScreen::MainMenu;
    undying::client::ui::MenuBackdrop menu_backdrop;
    undying::client::ui::MenuState menu_state;
    std::string init_error;
    std::uint32_t entered_match_id = 0;
};

std::filesystem::path resolve_base_path() {
    if (const char* base = SDL_GetBasePath()) {
        return std::filesystem::path(base);
    }
    return std::filesystem::current_path();
}

std::filesystem::path resolve_pref_path(const std::filesystem::path& base_path) {
    if (char* pref = SDL_GetPrefPath("Undying", "Undying")) {
        std::filesystem::path result(pref);
        SDL_free(pref);
        return result;
    }
    return base_path / "data";
}

void stop_local_server(ClientApp& app) {
    if (app.local_server) {
        app.local_server->stop();
        app.local_server.reset();
    }
    app.menu_state.hosting_local_server = false;
    app.menu_state.local_server_ip.clear();
    app.menu_state.local_server_port = 0;
    app.auto_open_create_match = false;
}

void start_local_server_and_connect(ClientApp& app) {
    stop_local_server(app);
    app.menu_state.local_host_error.clear();
    app.net.clear_error();

    auto srv = std::make_unique<undying::server::GameServer>(app.registry, app.pref_path);
    const int base_port = std::clamp(app.menu_state.server_port, 1, 65535);
    bool started = false;
    for (int offset = 0; offset <= 16; ++offset) {
        const int candidate = base_port + offset;
        if (candidate > 65535) {
            break;
        }
        if (srv->start(static_cast<std::uint16_t>(candidate), false)) {
            started = true;
            break;
        }
    }

    if (!started) {
        app.menu_state.local_host_error =
            "Failed to start local server (ports " + std::to_string(base_port) + "-" +
            std::to_string(std::min(65535, base_port + 16)) + " unavailable).";
        return;
    }

    const std::uint16_t port = srv->bound_port();
    app.local_server = std::move(srv);
    app.menu_state.hosting_local_server = true;
    app.menu_state.local_server_ip = undying::client::detect_local_lan_ipv4();
    app.menu_state.local_server_port = port;
    app.auto_open_create_match = true;

    if (!app.net.connect("127.0.0.1", port, app.registry.manifest_hash(), app.menu_state.player_name_buf.data())) {
        stop_local_server(app);
    }
}

void copy_str_to_buf(char* dst, std::size_t dst_size, const std::string& src) {
    if (dst_size == 0) return;
    std::snprintf(dst, dst_size, "%s", src.c_str());
}

void restore_menu_backdrop(ClientApp& app) {
    if (app.renderer_25d && app.anim_cache) {
        app.menu_backdrop.restore_default(app.registry, *app.renderer_25d, *app.anim_cache);
    }
}

} // namespace

SDL_AppResult SDL_AppInit(void** appstate, int /*argc*/, char* /*argv*/[]) {
    auto* app = new ClientApp();
    *appstate = app; // SDL_AppQuit always runs on exit/failure and tears down initialized subsystems

    SDL_SetAppMetadata("Undying", UNDYING_VERSION_STRING, "com.undying.client");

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
    app->pref_path = resolve_pref_path(base_path);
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
                copy_str_to_buf(app->menu_state.server_host_buf.data(), app->menu_state.server_host_buf.size(),
                                cfg["last_server_host"].as<std::string>());
            }
            if (cfg["last_server_port"]) app->menu_state.server_port = cfg["last_server_port"].as<int>();
            if (cfg["player_name"]) {
                copy_str_to_buf(app->menu_state.player_name_buf.data(), app->menu_state.player_name_buf.size(),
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

#if !defined(__APPLE__)
    {
        const std::filesystem::path icon_path = base_path / "media" / "ui" / "app_icon.png";
        if (std::filesystem::exists(icon_path)) {
            if (SDL_Surface* icon_surface = SDL_LoadPNG(icon_path.string().c_str())) {
                if (!SDL_SetWindowIcon(app->window, icon_surface)) {
                    SDL_Log("SDL_SetWindowIcon skipped: %s", SDL_GetError());
                }
                SDL_DestroySurface(icon_surface);
            } else {
                SDL_Log("Failed to load window icon '%s': %s", icon_path.string().c_str(), SDL_GetError());
            }
        }
    }
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    app->imgui_ini_path = (app->pref_path / "imgui.ini").string();
    ImGui::GetIO().IniFilename = app->imgui_ini_path.c_str();
    ImGui::StyleColorsDark();
    ImGui_ImplSDL3_InitForSDLRenderer(app->window, app->renderer);
    ImGui_ImplSDLRenderer3_Init(app->renderer);
    app->imgui_ready = true;

    try {
        app->registry.load_from_directory(base_path / "config");
        app->audio.initialize(app->registry.audio_config(), base_path);
        app->audio.play_playlist("menu");
        app->textures = std::make_unique<undying::client::TextureCache>(app->renderer, base_path);
        app->anim_cache = std::make_unique<undying::client::AnimationCache>(*app->textures);
        app->renderer_25d = std::make_unique<undying::client::Renderer25D>(app->renderer, *app->textures);
        if (!app->registry.maps().empty()) {
            restore_menu_backdrop(*app);
        }
        app->sandbox = std::make_unique<undying::client::SandboxScene>(
            app->registry, *app->textures, *app->renderer_25d, app->audio, *app->anim_cache);
        app->multiplayer = std::make_unique<undying::client::MultiplayerScene>(
            app->registry, *app->textures, *app->renderer_25d, app->audio, app->net, *app->anim_cache);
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
        if (app && app->screen == AppScreen::CreateMatch) {
            app->screen = AppScreen::MatchBrowser;
            restore_menu_backdrop(*app);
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

    // Pump local embedded server (if hosting), then client network & sync app screen
    if (app->local_server) {
        app->local_server->step(dt);
    }
    app->net.poll();

    if (app->local_server && app->net.state() == undying::client::ConnectionState::Disconnected) {
        stop_local_server(*app);
    }

    if (app->screen == AppScreen::MainMenu && app->net.is_connected()) {
        if (app->auto_open_create_match) {
            app->auto_open_create_match = false;
            app->screen = AppScreen::CreateMatch;
            if (app->renderer_25d && app->anim_cache) {
                app->menu_backdrop.apply(app->registry, *app->renderer_25d, *app->anim_cache,
                                         app->menu_state.create_map_idx, app->menu_state.create_difficulty_idx);
            }
        } else {
            app->screen = AppScreen::MatchBrowser;
        }
    } else if ((app->screen == AppScreen::MatchBrowser || app->screen == AppScreen::CreateMatch ||
                app->screen == AppScreen::LobbyRoom || app->screen == AppScreen::InMatch) &&
               app->net.state() == undying::client::ConnectionState::Disconnected) {
        app->screen = AppScreen::MainMenu;
        app->entered_match_id = 0;
        app->menu_state.lobby_ready = false;
        restore_menu_backdrop(*app);
        app->audio.play_playlist("menu");
    } else if ((app->screen == AppScreen::MatchBrowser || app->screen == AppScreen::CreateMatch) &&
               app->net.lobby_state()) {
        app->menu_state.lobby_ready = false;
        app->screen = AppScreen::LobbyRoom;
        int map_idx = 0;
        const std::string& lobby_map_id = app->net.lobby_state()->map_id;
        for (std::size_t i = 0; i < app->registry.maps().size(); ++i) {
            if (app->registry.maps()[i].id == lobby_map_id) {
                map_idx = static_cast<int>(i);
                break;
            }
        }
        if (app->renderer_25d && app->anim_cache) {
            app->menu_backdrop.apply(app->registry, *app->renderer_25d, *app->anim_cache, map_idx,
                                     app->menu_state.create_difficulty_idx);
        }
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
        undying::client::ui::MenuContext menu_ctx{app->registry, app->audio,        app->net,
                                                  *app->renderer_25d, *app->anim_cache, app->menu_backdrop,
                                                  app->screen,   app->menu_state};
        switch (app->screen) {
            case AppScreen::MainMenu:
                undying::client::ui::draw_main_menu_ui(menu_ctx);
                if (menu_ctx.host_local_requested) {
                    start_local_server_and_connect(*app);
                } else if (menu_ctx.enter_sandbox_requested) {
                    app->sandbox->initialize();
                    app->screen = AppScreen::OfflineSandbox;
                }
                break;
            case AppScreen::MatchBrowser:
                undying::client::ui::draw_match_browser_ui(menu_ctx);
                break;
            case AppScreen::CreateMatch:
                undying::client::ui::draw_create_match_ui(menu_ctx);
                break;
            case AppScreen::LobbyRoom:
                undying::client::ui::draw_lobby_room_ui(menu_ctx);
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
        app->menu_state.lobby_ready = false;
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
        } else if (app->renderer_25d && app->anim_cache) {
            app->menu_backdrop.render(*app->renderer_25d, *app->anim_cache, dt);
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
    stop_local_server(*app);
    app->multiplayer.reset();
    app->sandbox.reset();
    app->menu_backdrop.clear();
    app->anim_cache.reset();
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
