#include "ui/MenuScreens.hpp"

#include "ui/LeaderboardUi.hpp"

#include <imgui.h>

#include <algorithm>
#include <string>

namespace undying::client::ui {

namespace {

std::string default_soldier_id_for(const ContentRegistry& registry) {
    return registry.soldiers().empty() ? std::string("idf") : registry.soldiers().front().id;
}

} // namespace

void draw_main_menu_ui(MenuContext& ctx) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.90f);
    ImGui::Begin("UNDYING - Main Menu", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    ImGui::TextDisabled("2.5D Cooperative Survival Shooter | Manifest 0x%016llx",
                        static_cast<unsigned long long>(ctx.registry.manifest_hash()));
    ImGui::Separator();

    ImGui::InputText("Nickname", ctx.state.player_name_buf.data(), ctx.state.player_name_buf.size());
    ImGui::InputText("Server Host", ctx.state.server_host_buf.data(), ctx.state.server_host_buf.size());
    ImGui::InputInt("Server Port", &ctx.state.server_port);
    ctx.state.server_port = std::clamp(ctx.state.server_port, 1, 65535);

    if (!ctx.state.local_host_error.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", ctx.state.local_host_error.c_str());
    }
    if (!ctx.net.last_error().empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", ctx.net.last_error().c_str());
    }

    ImGui::Spacing();
    const bool busy = (ctx.net.state() == ConnectionState::Connecting ||
                       ctx.net.state() == ConnectionState::Handshaking);

    if (busy) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "Connecting & verifying manifest...");
        ImGui::Dummy(ImVec2(0.0f, 18.0f));
        if (ImGui::Button("Cancel", ImVec2(-1.0f, 36.0f))) {
            ctx.net.disconnect();
        }
    } else {
        ImGui::Dummy(ImVec2(0.0f, 12.0f));
        if (ImGui::Button("Play Solo / Host Local Game", ImVec2(-1.0f, 42.0f))) {
            ctx.host_local_requested = true;
        }
        ImGui::TextDisabled("Solo / Host runs a local server automatically (LAN friends can join your IP).");
        ImGui::Spacing();
        if (ImGui::Button("Connect to Multiplayer Server", ImVec2(-1.0f, 38.0f))) {
            ctx.state.local_host_error.clear();
            ctx.net.connect(ctx.state.server_host_buf.data(), static_cast<std::uint16_t>(ctx.state.server_port),
                            ctx.registry.manifest_hash(), ctx.state.player_name_buf.data());
        }
        ImGui::Spacing();
        if (ImGui::Button("Play Offline 2.5D Sandbox", ImVec2(-1.0f, 34.0f))) {
            ctx.enter_sandbox_requested = true;
        }
    }

    ImGui::Separator();
    bool muted = ctx.audio.muted();
    if (ImGui::Checkbox("Mute Music", &muted)) {
        ctx.audio.set_muted(muted);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("| ESC: Quit");

    ImGui::End();
}

void draw_match_browser_ui(MenuContext& ctx) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(720.0f, 520.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("UNDYING - Multiplayer Server Browser", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    ImGui::Text("Connected as %s (Player #%u)  |  Ping: %u ms", ctx.state.player_name_buf.data(),
                ctx.net.player_id(), ctx.net.ping_ms());
    const float btn_w = ctx.state.hosting_local_server ? 140.0f : 104.0f;
    ImGui::SameLine(ImGui::GetWindowWidth() - btn_w - 16.0f);
    if (ImGui::Button(ctx.state.hosting_local_server ? "Stop Local Server" : "Disconnect", ImVec2(btn_w, 0.0f))) {
        ctx.net.disconnect();
        ctx.screen = AppScreen::MainMenu;
        ImGui::End();
        return;
    }

    if (ctx.state.hosting_local_server) {
        if (!ctx.state.local_server_ip.empty()) {
            ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.55f, 1.0f),
                               "Hosting local server at %s:%u (same Wi-Fi / LAN)",
                               ctx.state.local_server_ip.c_str(),
                               static_cast<unsigned>(ctx.state.local_server_port));
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy IP")) {
                ImGui::SetClipboardText(ctx.state.local_server_ip.c_str());
            }
        } else {
            ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.55f, 1.0f),
                               "Hosting local server on UDP port %u (LAN teammates can join via your IP:%u)",
                               static_cast<unsigned>(ctx.state.local_server_port),
                               static_cast<unsigned>(ctx.state.local_server_port));
        }
    }

    if (!ctx.net.last_error().empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", ctx.net.last_error().c_str());
    }

    const std::string default_soldier_id = default_soldier_id_for(ctx.registry);

    if (ImGui::Button("Create New Match", ImVec2(200.0f, 34.0f))) {
        ctx.net.clear_error();
        ctx.screen = AppScreen::CreateMatch;
        ctx.backdrop.apply(ctx.registry, ctx.renderer, ctx.anims, ctx.state.create_map_idx,
                           ctx.state.create_difficulty_idx);
    }

    ImGui::SeparatorText("Join Existing Match");
    ImGui::SetNextItemWidth(160.0f);
    ImGui::InputInt("Match ID", &ctx.state.join_match_id_input);
    ImGui::SameLine();
    if (ImGui::Button("Join by ID", ImVec2(120.0f, 0.0f))) {
        ctx.net.clear_error();
        ctx.net.join_match(static_cast<std::uint32_t>(std::max(0, ctx.state.join_match_id_input)), default_soldier_id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh List", ImVec2(120.0f, 0.0f))) {
        ctx.net.request_match_list();
    }
    ImGui::SameLine();
    if (ImGui::Button("Leaderboards", ImVec2(140.0f, 0.0f))) {
        ctx.net.request_leaderboards();
        ctx.state.show_leaderboards = true;
    }

    ImGui::Spacing();
    if (ImGui::BeginTable("MatchesTable", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Match ID");
        ImGui::TableSetupColumn("Mode");
        ImGui::TableSetupColumn("Map");
        ImGui::TableSetupColumn("Difficulty");
        ImGui::TableSetupColumn("Players");
        ImGui::TableSetupColumn("Action");
        ImGui::TableHeadersRow();

        for (const auto& m : ctx.net.match_list()) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("#%u", m.match_id);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(std::string(net::game_mode_name(m.mode)).c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(m.map_id.c_str());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(std::string(net::difficulty_name(m.difficulty)).c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::Text("%u / %u%s", m.player_count, m.max_players, m.in_progress ? " (In Game)" : "");
            ImGui::TableSetColumnIndex(5);
            ImGui::PushID(static_cast<int>(m.match_id));
            if (m.in_progress) {
                ImGui::TextDisabled("Started");
            } else if (ImGui::SmallButton("Join")) {
                ctx.net.clear_error();
                ctx.net.join_match(m.match_id, default_soldier_id);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::End();

    if (ctx.state.show_leaderboards) {
        ImGui::SetNextWindowSize(ImVec2(800.0f, 390.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Persistent Leaderboards", &ctx.state.show_leaderboards)) {
            if (const auto& lb = ctx.net.leaderboards()) {
                auto draw_mode_panel = [](const char* id_prefix, const char* subtitle, const char* time_title,
                                          const char* empty_msg, const net::ModeLeaderboards& mlb) {
                    ImGui::TextDisabled("%s", subtitle);
                    ImGui::Spacing();
                    if (mlb.top_time.empty() && mlb.top_kills.empty() && mlb.top_bullets.empty()) {
                        ImGui::TextDisabled("%s", empty_msg);
                        return;
                    }
                    draw_mode_leaderboard_tables(id_prefix, time_title, mlb);
                };

                if (ImGui::BeginTabBar("LeaderboardModeTabs")) {
                    if (ImGui::BeginTabItem("Survival")) {
                        draw_mode_panel("Surv",
                                        "Endless horde mode - longest survival time ranks #1.",
                                        "Longest Survival",
                                        "No Survival runs recorded yet.",
                                        lb->survival);
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Clear the Zone (Wins)")) {
                        draw_mode_panel("CTZ",
                                        "Victorious clears only - fastest completion time ranks #1.",
                                        "Fastest Clear",
                                        "No victorious Clear the Zone runs yet. Clear all waves to qualify!",
                                        lb->clear_the_zone);
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Campaign (Wins)")) {
                        draw_mode_panel("Camp",
                                        "Successful extractions only - fastest extraction time ranks #1.",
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

void draw_create_match_ui(MenuContext& ctx) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("UNDYING - Create Match", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    if (!ctx.net.last_error().empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", ctx.net.last_error().c_str());
    }

    const char* mode_names[] = {"Clear the Zone", "Survival", "Campaign"};
    ImGui::Combo("Game Mode", &ctx.state.create_mode_idx, mode_names, 3);
    ctx.state.create_mode_idx = std::clamp(ctx.state.create_mode_idx, 0, 2);
    const std::string_view mode_desc =
        net::game_mode_description(static_cast<net::GameMode>(ctx.state.create_mode_idx));
    if (!mode_desc.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%.*s", static_cast<int>(mode_desc.size()), mode_desc.data());
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }

    if (!ctx.registry.maps().empty()) {
        const int map_count = static_cast<int>(ctx.registry.maps().size());
        ctx.state.create_map_idx = std::clamp(ctx.state.create_map_idx, 0, map_count - 1);
        const auto& cur_map = ctx.registry.maps()[static_cast<std::size_t>(ctx.state.create_map_idx)];
        if (ImGui::BeginCombo("Map", cur_map.display_name.c_str())) {
            for (std::size_t i = 0; i < ctx.registry.maps().size(); ++i) {
                const bool selected = (static_cast<int>(i) == ctx.state.create_map_idx);
                if (ImGui::Selectable(ctx.registry.maps()[i].display_name.c_str(), selected)) {
                    if (ctx.state.create_map_idx != static_cast<int>(i)) {
                        ctx.state.create_map_idx = static_cast<int>(i);
                        ctx.backdrop.apply(ctx.registry, ctx.renderer, ctx.anims, ctx.state.create_map_idx,
                                           ctx.state.create_difficulty_idx);
                    }
                }
            }
            ImGui::EndCombo();
        }
    }

    const char* difficulty_names[] = {"Easy", "Normal", "Hard", "Nightmare"};
    ImGui::SetNextItemWidth(250.0f);
    if (ImGui::Combo("Difficulty", &ctx.state.create_difficulty_idx, difficulty_names, 4)) {
        ctx.backdrop.apply(ctx.registry, ctx.renderer, ctx.anims, ctx.state.create_map_idx,
                           ctx.state.create_difficulty_idx);
    }

    ImGui::InputInt("Seed (0 = random)", &ctx.state.create_seed);
    ImGui::Dummy(ImVec2(0.0f, 12.0f));

    const std::string default_soldier_id = default_soldier_id_for(ctx.registry);
    if (ImGui::Button("Create Match", ImVec2(200.0f, 36.0f))) {
        ctx.net.clear_error();
        const std::string map_id =
            ctx.registry.maps().empty()
                ? ""
                : ctx.registry.maps()[static_cast<std::size_t>(ctx.state.create_map_idx)].id;
        ctx.net.create_match(
            static_cast<net::GameMode>(ctx.state.create_mode_idx), map_id,
            static_cast<std::uint32_t>(std::max(0, ctx.state.create_seed)), default_soldier_id,
            static_cast<net::Difficulty>(std::clamp(ctx.state.create_difficulty_idx, 0, 3)));
    }
    ImGui::SameLine();
    if (ImGui::Button("Back", ImVec2(120.0f, 36.0f))) {
        ctx.net.clear_error();
        ctx.screen = AppScreen::MatchBrowser;
        ctx.backdrop.restore_default(ctx.registry, ctx.renderer, ctx.anims);
    }

    ImGui::End();
}

void draw_lobby_room_ui(MenuContext& ctx) {
    const auto& lobby_opt = ctx.net.lobby_state();
    if (!lobby_opt) {
        ctx.screen = AppScreen::MatchBrowser;
        return;
    }
    const auto& lobby = *lobby_opt;

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(640.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("UNDYING - Match Lobby", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.55f, 1.0f), "Match ID: #%u   (Share this ID with teammates!)",
                       lobby.match_id);
    if (ctx.state.hosting_local_server) {
        if (!ctx.state.local_server_ip.empty()) {
            ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.55f, 1.0f),
                               "LAN Join Address: %s:%u",
                               ctx.state.local_server_ip.c_str(),
                               static_cast<unsigned>(ctx.state.local_server_port));
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy IP")) {
                ImGui::SetClipboardText(ctx.state.local_server_ip.c_str());
            }
            ImGui::TextDisabled("Add AI Soldiers below or share this IP + port with friends on the same Wi-Fi.");
        } else {
            ImGui::TextDisabled("Hosting locally on UDP port %u - add AI Soldiers below or let LAN friends join your IP.",
                                static_cast<unsigned>(ctx.state.local_server_port));
        }
    }
    ImGui::Text("Mode: %s  |  Map: %s  |  Difficulty: %s  |  Seed: %u",
                std::string(net::game_mode_name(lobby.mode)).c_str(), lobby.map_id.c_str(),
                std::string(net::difficulty_name(lobby.difficulty)).c_str(), lobby.seed);

    if (!ctx.net.last_error().empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.38f, 0.38f, 1.0f), "%s", ctx.net.last_error().c_str());
    }

    if (!ctx.registry.soldiers().empty()) {
        const int soldier_count = static_cast<int>(ctx.registry.soldiers().size());
        ctx.state.selected_soldier_idx = std::clamp(ctx.state.selected_soldier_idx, 0, soldier_count - 1);
        const auto& cur_s = ctx.registry.soldiers()[static_cast<std::size_t>(ctx.state.selected_soldier_idx)];
        if (ImGui::BeginCombo("Your Soldier Class", cur_s.display_name.c_str())) {
            for (std::size_t i = 0; i < ctx.registry.soldiers().size(); ++i) {
                if (ImGui::Selectable(ctx.registry.soldiers()[i].display_name.c_str(),
                                      static_cast<int>(i) == ctx.state.selected_soldier_idx)) {
                    ctx.state.selected_soldier_idx = static_cast<int>(i);
                    ctx.net.update_lobby(ctx.registry.soldiers()[i].id, ctx.state.lobby_ready, false);
                }
            }
            ImGui::EndCombo();
        }
    }
    ImGui::Spacing();

    const bool is_host = (lobby.host_player_id == ctx.net.player_id());
    const bool show_action_col = is_host && !lobby.started;

    ImGui::SeparatorText("Squad Roster");
    if (ImGui::BeginTable("SquadTable", show_action_col ? 4 : 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Player");
        ImGui::TableSetupColumn("Soldier Class");
        ImGui::TableSetupColumn("Status");
        if (show_action_col) {
            ImGui::TableSetupColumn("Action");
        }
        ImGui::TableHeadersRow();

        for (const auto& p : lobby.players) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("%s%s%s%s", p.name.c_str(), p.is_bot ? " [AI]" : "",
                        p.player_id == lobby.host_player_id ? " [HOST]" : "",
                        p.player_id == ctx.net.player_id() ? " (You)" : "");
            ImGui::TableSetColumnIndex(1);
            const auto* sdef = ctx.registry.find_soldier(p.soldier_id);
            ImGui::TextUnformatted(sdef ? sdef->display_name.c_str() : p.soldier_id.c_str());
            ImGui::TableSetColumnIndex(2);
            if (p.ready) {
                ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f), "READY");
            } else {
                ImGui::TextDisabled("Waiting");
            }
            if (show_action_col) {
                ImGui::TableSetColumnIndex(3);
                if (p.is_bot) {
                    ImGui::PushID(static_cast<int>(p.player_id));
                    if (ImGui::SmallButton("Remove")) {
                        ctx.net.remove_bot(p.player_id);
                    }
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndTable();
    }

    if (is_host && !lobby.started && !ctx.registry.soldiers().empty()) {
        ImGui::Spacing();
        const int soldier_count = static_cast<int>(ctx.registry.soldiers().size());
        ctx.state.bot_soldier_idx = std::clamp(ctx.state.bot_soldier_idx, 0, soldier_count - 1);
        const auto& cur_bot_s = ctx.registry.soldiers()[static_cast<std::size_t>(ctx.state.bot_soldier_idx)];
        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::BeginCombo("AI Soldier Class", cur_bot_s.display_name.c_str())) {
            for (std::size_t i = 0; i < ctx.registry.soldiers().size(); ++i) {
                if (ImGui::Selectable(ctx.registry.soldiers()[i].display_name.c_str(),
                                      static_cast<int>(i) == ctx.state.bot_soldier_idx)) {
                    ctx.state.bot_soldier_idx = static_cast<int>(i);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(lobby.players.size() >= 4);
        if (ImGui::Button("Add AI Soldier")) {
            ctx.net.clear_error();
            ctx.net.add_bot(ctx.registry.soldiers()[static_cast<std::size_t>(ctx.state.bot_soldier_idx)].id);
        }
        ImGui::EndDisabled();
    }

    ImGui::Dummy(ImVec2(0.0f, 20.0f));

    const std::string cur_soldier_id =
        ctx.registry.soldiers().empty()
            ? std::string("idf")
            : ctx.registry.soldiers()[static_cast<std::size_t>(ctx.state.selected_soldier_idx)].id;

    if (ImGui::Button(ctx.state.lobby_ready ? "Unready" : "Ready Up", ImVec2(160.0f, 36.0f))) {
        ctx.state.lobby_ready = !ctx.state.lobby_ready;
        ctx.net.update_lobby(cur_soldier_id, ctx.state.lobby_ready, false);
    }

    bool all_ready = !lobby.players.empty();
    for (const auto& p : lobby.players) {
        if (!p.ready) {
            all_ready = false;
            break;
        }
    }

    if (is_host) {
        ImGui::SameLine();
        ImGui::BeginDisabled(!all_ready);
        if (ImGui::Button("Start Match", ImVec2(180.0f, 36.0f))) {
            ctx.net.clear_error();
            ctx.net.update_lobby(cur_soldier_id, ctx.state.lobby_ready, true);
        }
        ImGui::EndDisabled();
    }

    ImGui::SameLine();
    if (ImGui::Button("Leave Lobby", ImVec2(140.0f, 36.0f))) {
        ctx.state.lobby_ready = false;
        ctx.net.leave_match();
        ctx.net.request_match_list();
        ctx.screen = AppScreen::MatchBrowser;
        ctx.backdrop.restore_default(ctx.registry, ctx.renderer, ctx.anims);
    }

    if (!all_ready) {
        ImGui::Spacing();
        ImGui::TextDisabled("All players must click Ready Up before the host can start.");
    }

    ImGui::End();
}

} // namespace undying::client::ui
