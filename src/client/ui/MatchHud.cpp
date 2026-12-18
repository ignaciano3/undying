#include "ui/MatchHud.hpp"

#include "render/SceneVisuals.hpp"
#include "ui/LeaderboardUi.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace undying::client::ui {

namespace {

constexpr ImGuiWindowFlags kHudFlags =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
    ImGuiWindowFlags_NoMove;

struct PlayerDisplayInfo {
    std::string name;
    bool is_bot = false;
};

PlayerDisplayInfo lookup_player_info(const NetworkClient& net, std::uint32_t player_id) {
    PlayerDisplayInfo info;
    info.is_bot = net::is_bot_player_id(player_id);
    if (const auto& lobby = net.lobby_state()) {
        for (const auto& p : lobby->players) {
            if (p.player_id == player_id) {
                info.name = p.name;
                info.is_bot = info.is_bot || p.is_bot;
                return info;
            }
        }
    }
    info.name = "Player #" + std::to_string(player_id);
    return info;
}

std::string resolve_paused_by(const NetworkClient& net, std::uint32_t player_id) {
    if (player_id == net.player_id()) {
        return "You";
    }
    return lookup_player_info(net, player_id).name;
}

bool draw_hud_icon(const TextureEntry* tex, float target_h) {
    if (!tex || !tex->texture || tex->width <= 0 || tex->height <= 0) {
        return false;
    }
    const float aspect = static_cast<float>(tex->width) / static_cast<float>(tex->height);
    const ImTextureID tid = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(tex->texture));
    ImGui::Image(tid, ImVec2(target_h * aspect, target_h));
    return true;
}

void draw_objective_banner(const ImVec2& vp_size, net::GameMode active_mode, const net::WorldSnapshotMsg* snap) {
    ImGui::SetNextWindowPos(ImVec2(vp_size.x * 0.5f, 16.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.78f);
    ImGui::Begin("##ObjectiveBanner", nullptr, kHudFlags);
    ImGui::SetWindowFontScale(1.3f);
    if (snap) {
        if (active_mode == net::GameMode::ClearTheZone) {
            ImGui::Text("Clear the Zone  |  Remaining Infected: %u",
                        static_cast<unsigned>(snap->remaining_enemies));
        } else if (active_mode == net::GameMode::Survival) {
            ImGui::Text("Survival  |  Wave %u  |  Active Infected: %u",
                        static_cast<unsigned>(snap->wave_number), static_cast<unsigned>(snap->remaining_enemies));
        } else if (snap->extraction_active) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f),
                               "EXTRACTION INBOUND — HOLD OUT FOR %.1f s!", snap->extraction_timer);
        } else {
            ImGui::TextUnformatted("Campaign Progress:");
            ImGui::SameLine();
            ImGui::ProgressBar(snap->campaign_progress, ImVec2(220.0f, 18.0f));
        }
        ImGui::SameLine();
        const ImVec4 phase_col = (snap->director_phase == net::DirectorPhase::Peak)
                                     ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
                                     : (snap->director_phase == net::DirectorPhase::Relax
                                            ? ImVec4(0.45f, 0.90f, 0.55f, 1.0f)
                                            : ImVec4(1.0f, 0.82f, 0.35f, 1.0f));
        ImGui::TextColored(phase_col, " [%s]", std::string(net::director_phase_name(snap->director_phase)).c_str());
    } else {
        ImGui::TextUnformatted("Awaiting Match State...");
    }
    ImGui::SetWindowFontScale(1.0f);
    ImGui::End();
}

void draw_match_stats(const ImVec2& vp_size, std::uint32_t match_id, const NetworkClient& net,
                      const net::WorldSnapshotMsg* snap) {
    ImGui::SetNextWindowPos(ImVec2(vp_size.x - 16.0f, 16.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("##MatchStatsHUD", nullptr, kHudFlags);
    ImGui::Text("Match #%u  |  Ping: %u ms", match_id, net.ping_ms());
    ImGui::Text("Time: %.1fs  |  Kills: %u  |  Bullets: %u",
                snap ? snap->elapsed_sec : 0.0f,
                snap ? snap->kills : 0U,
                snap ? snap->bullets_fired : 0U);
    ImGui::End();
}

void draw_squad_panel(const ContentRegistry& registry, const NetworkClient& net,
                      const std::vector<HudSoldierView>& soldiers) {
    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("##SquadHUD", nullptr, kHudFlags);
    if (soldiers.empty()) {
        ImGui::TextDisabled("Deploying squad...");
    } else {
        const int max_downs = std::max(1, registry.gameplay_config().max_downs_before_death);
        for (std::size_t i = 0; i < soldiers.size(); ++i) {
            const auto& st = *soldiers[i].state;
            const auto* sdef = registry.find_soldier_by_id(st.content_id);
            const bool is_local = (st.owner_player_id == net.player_id());
            const PlayerDisplayInfo pinfo = lookup_player_info(net, st.owner_player_id);

            if (i > 0) {
                ImGui::Spacing();
            }

            std::string label;
            if (pinfo.is_bot) {
                label += "[AI] ";
            }
            label += pinfo.name;
            if (is_local) {
                label += " (You)";
            }

            ImGui::Text("%s — %s", label.c_str(), sdef ? sdef->display_name.c_str() : "Soldier");
            ImGui::SameLine();
            const ImVec4 downs_col = st.downs_count > 0
                                         ? ImVec4(1.0f, 0.70f, 0.28f, 1.0f)
                                         : ImVec4(0.72f, 0.76f, 0.80f, 1.0f);
            ImGui::TextColored(downs_col, " [Downs %u/%d]", static_cast<unsigned>(st.downs_count), max_downs);

            if (!st.alive) {
                ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "DEAD");
            } else if (st.downed) {
                ImGui::TextColored(ImVec4(1.0f, 0.30f, 0.30f, 1.0f), "DOWNED (%.1fs) — Hold E to Revive!",
                                   st.bleedout_timer);
                if (st.revive_progress > 0.01f) {
                    ImGui::ProgressBar(st.revive_progress, ImVec2(170.0f, 14.0f), "Reviving");
                }
            } else {
                const float hp_frac = st.max_health > 0.0f ? std::clamp(st.health / st.max_health, 0.0f, 1.0f) : 0.0f;
                const ImVec4 hp_col = (hp_frac > 0.6f)
                                          ? ImVec4(0.24f, 0.80f, 0.34f, 1.0f)
                                          : (hp_frac > 0.3f ? ImVec4(0.92f, 0.76f, 0.22f, 1.0f)
                                                            : ImVec4(0.90f, 0.25f, 0.25f, 1.0f));
                char hp_buf[32];
                std::snprintf(hp_buf, sizeof(hp_buf), "%.0f / %.0f", st.health, st.max_health);
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, hp_col);
                ImGui::ProgressBar(hp_frac, ImVec2(170.0f, 16.0f), hp_buf);
                ImGui::PopStyleColor();

                if (st.temp_health > 0.5f) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "+%.0f temp", st.temp_health);
                }
                if (st.pinned) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "PINNED!");
                }
            }
        }
    }
    ImGui::End();
}

void draw_offscreen_alerts(const ImVec2& vp_size, bool left_alert, bool right_alert) {
    if (left_alert) {
        ImGui::SetNextWindowPos(ImVec2(18.0f, vp_size.y * 0.5f), ImGuiCond_Always);
        ImGui::Begin("##OffLeft", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "<<< ALLY NEEDS HELP!");
        ImGui::End();
    }
    if (right_alert) {
        ImGui::SetNextWindowPos(ImVec2(vp_size.x - 210.0f, vp_size.y * 0.5f), ImGuiCond_Always);
        ImGui::Begin("##OffRight", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "ALLY NEEDS HELP! >>>");
        ImGui::End();
    }
}

void draw_pause_overlay(const ImVec2& vp_size, AudioManager& audio, NetworkClient& net,
                        const net::WorldSnapshotMsg& snap, bool& wants_leave_match) {
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), vp_size, IM_COL32(0, 0, 0, 115));

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.94f);
    ImGui::Begin("GAME PAUSED", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);

    const std::string paused_by = resolve_paused_by(net, snap.paused_by_player_id);
    ImGui::Text("Paused by %s", paused_by.c_str());
    ImGui::Spacing();

    if (ImGui::Button("Resume", ImVec2(-1.0f, 38.0f))) {
        net.set_paused(false);
    }
    if (ImGui::Button("Leave Match", ImVec2(-1.0f, 36.0f))) {
        wants_leave_match = true;
    }

    ImGui::SeparatorText("Audio");
    draw_audio_controls(audio);

    ImGui::SeparatorText("Controls");
    ImGui::BulletText("WASD / Arrows: Move");
    ImGui::BulletText("Shift: Sprint");
    ImGui::BulletText("Space / J: Shoot");
    ImGui::BulletText("R: Reload");
    ImGui::BulletText("Q: Switch Weapon");
    ImGui::BulletText("K / F: Shove");
    ImGui::BulletText("G: Hold & Release Grenade / Airstrike");
    ImGui::BulletText("Tab / C: Cycle Grenade");
    ImGui::BulletText("E: Pickup / Revive / Heal Ally");
    ImGui::BulletText("H: Use Medkit / Pills");
    ImGui::BulletText("ESC / P: Pause");
    ImGui::BulletText("F1: Dev Tools");
    ImGui::BulletText("F2: Hitboxes");

    ImGui::End();
}

void draw_match_over_overlay(net::GameMode active_mode, NetworkClient& net, const net::WorldSnapshotMsg& snap,
                             bool& wants_leave_match) {
    const auto& res = net.match_result();
    const bool is_survival = (active_mode == net::GameMode::Survival);
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(760.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.94f);
    ImGui::Begin("##MatchOver", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoTitleBar);
    if (snap.victory) {
        ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f),
                           active_mode == net::GameMode::Campaign ? "VICTORY — EXTRACTED SAFELY!"
                                                                  : "VICTORY — ZONE CLEARED!");
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.30f, 0.30f, 1.0f),
                           is_survival ? "SURVIVAL RUN ENDED" : "SQUAD WIPED — DEFEAT");
    }
    ImGui::Separator();
    const char* time_label = is_survival ? "Time Survived" : (snap.victory ? "Clear Time" : "Time Elapsed");
    ImGui::Text("%s: %.1fs%s   |   Infected Killed: %u%s   |   Bullets Fired: %u%s",
                time_label, snap.elapsed_sec,
                (res && res->rank_time > 0) ? (" (#" + std::to_string(res->rank_time) + ")").c_str() : "",
                snap.kills,
                (res && res->rank_kills > 0) ? (" (#" + std::to_string(res->rank_kills) + ")").c_str() : "",
                snap.bullets_fired,
                (res && res->rank_bullets > 0) ? (" (#" + std::to_string(res->rank_bullets) + ")").c_str() : "");

    if (!is_survival && !snap.victory) {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.32f, 1.0f),
                           "Defeat — Finish the level to qualify for the %s leaderboard.",
                           std::string(net::game_mode_name(active_mode)).c_str());
    }

    if (res) {
        const auto& mode_lb = res->leaderboards.for_mode(active_mode);
        const std::string header = std::string(net::game_mode_name(active_mode)) +
                                   (is_survival ? " Leaderboard (Top 5)" : " Victories Leaderboard (Top 5)");
        ImGui::Spacing();
        ImGui::SeparatorText(header.c_str());
        if (mode_lb.top_time.empty()) {
            ImGui::TextDisabled(is_survival ? "No Survival runs recorded yet."
                                            : "No victorious runs recorded for this mode yet.");
        } else {
            const char* time_board_title =
                is_survival ? "Longest Survival"
                            : (active_mode == net::GameMode::Campaign ? "Fastest Extraction" : "Fastest Clear");
            draw_mode_leaderboard_tables("MatchOver", time_board_title, mode_lb);
        }
    }

    ImGui::Spacing();
    if (ImGui::Button("Return to Server Browser", ImVec2(-1.0f, 38.0f))) {
        wants_leave_match = true;
    }
    ImGui::End();
}

void draw_inspector_window(const ContentRegistry& registry, Renderer25D& renderer, AudioManager& audio,
                           NetworkClient& net, Camera25D& camera, net::GameMode active_mode, MatchHudState& state,
                           bool& wants_leave_match) {
    ImGui::SetNextWindowPos(ImVec2(16.0f, 175.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.88f);
    ImGui::Begin("Match Controls & Developer Tools (F1)", &state.show_inspector, ImGuiWindowFlags_AlwaysAutoResize);

    ImGui::SeparatorText("2.5D Display & Audio");
    float pale = renderer.mood_pale_blend();
    if (ImGui::SliderFloat("Bright <-> Pale Mood", &pale, 0.0f, 1.0f)) {
        state.manual_mood_override = true;
        renderer.set_mood_pale_blend(pale);
    }
    bool fg = renderer.foreground_occluders_enabled();
    if (ImGui::Checkbox("Foreground Parallax Occluders", &fg)) {
        renderer.set_foreground_occluders_enabled(fg);
    }
    ImGui::Checkbox("Vertical Camera Follow", &camera.vertical_follow_enabled);
    bool dbg = renderer.debug_overlay();
    if (ImGui::Checkbox("Debug Footprints (F2)", &dbg)) {
        renderer.set_debug_overlay(dbg);
    }
    draw_audio_controls(audio);

    ImGui::SeparatorText("Developer / QA Cheats");
    if (!net.server_cheats_enabled()) {
        ImGui::TextDisabled("Cheats disabled on server (enable_cheats: false).");
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.32f, 1.0f),
                           "Server cheats active (cheated runs are unranked).");
        if (ImGui::Checkbox("God Mode (No Damage)", &state.cheat_god_ui)) {
            net.send_cheat({net::CheatAction::ToggleGodMode, "", 0});
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Infinite Ammo & Zero CD", &state.cheat_inf_ammo_ui)) {
            net.send_cheat({net::CheatAction::ToggleInfiniteAmmo, "", 0});
        }

        if (ImGui::Button("Set HP = 1")) {
            net.send_cheat({net::CheatAction::SetHealthOne, "", 0});
        }
        ImGui::SameLine();
        if (ImGui::Button("Full Heal / Revive")) {
            net.send_cheat({net::CheatAction::HealFull, "", 0});
        }
        ImGui::SameLine();
        if (ImGui::Button("Kill All Infected")) {
            net.send_cheat({net::CheatAction::KillAllEnemies, "", 0});
        }

        if (!registry.enemies().empty()) {
            state.cheat_enemy_idx = std::clamp(state.cheat_enemy_idx, 0, static_cast<int>(registry.enemies().size()) - 1);
            auto enemy_label = [](const EnemyDef& e) {
                return e.display_name + " (" + std::string(enemy_category_name(e.category)) + ")";
            };
            const auto& cur_e = registry.enemies()[static_cast<std::size_t>(state.cheat_enemy_idx)];
            const std::string cur_label = enemy_label(cur_e);
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::BeginCombo("##CheatEnemy", cur_label.c_str())) {
                for (std::size_t i = 0; i < registry.enemies().size(); ++i) {
                    const std::string item_label = enemy_label(registry.enemies()[i]);
                    if (ImGui::Selectable(item_label.c_str(),
                                          static_cast<int>(i) == state.cheat_enemy_idx)) {
                        state.cheat_enemy_idx = static_cast<int>(i);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Spawn Enemy Ahead")) {
                net.send_cheat({net::CheatAction::SpawnEnemy,
                                registry.enemies()[static_cast<std::size_t>(state.cheat_enemy_idx)].id, 0});
            }
        }

        ImGui::TextUnformatted("Spawn Supply:");
        ImGui::SameLine();
        if (ImGui::SmallButton("Ammo")) {
            net.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::AmmoCrate)});
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Medkit")) {
            net.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::Medkit)});
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Pills")) {
            net.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::PainPills)});
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Grenades")) {
            net.send_cheat({net::CheatAction::SpawnPickup, "", static_cast<std::uint32_t>(net::NetPickupKind::GrenadePack)});
        }

        if (ImGui::Button(active_mode == net::GameMode::Campaign ? "Start Extraction Now"
                                                                 : "Trigger Horde Peak")) {
            net.send_cheat({net::CheatAction::TriggerExtraction, "", 0});
        }
    }

    ImGui::Separator();
    if (ImGui::Button("Leave Match & Return to Lobby")) {
        wants_leave_match = true;
    }
    ImGui::End();
}

} // namespace

void MatchHud::clear_cache() {
    hud_icons_.clear();
}

const TextureEntry* MatchHud::get_icon(TextureCache& textures, const std::string& relative_path) {
    if (auto it = hud_icons_.find(relative_path); it != hud_icons_.end()) {
        return it->second;
    }
    const TextureEntry* tex = nullptr;
    if (std::filesystem::exists(textures.base_path() / relative_path)) {
        tex = textures.load_trimmed(relative_path, SDL_SCALEMODE_NEAREST);
    }
    hud_icons_.emplace(relative_path, tex);
    return tex;
}

void MatchHud::render(const ContentRegistry& registry, TextureCache& textures, Renderer25D& renderer,
                      AudioManager& audio, NetworkClient& net, Camera25D& camera, std::uint32_t match_id,
                      net::GameMode active_mode, const std::vector<HudSoldierView>& soldiers, bool charging_throw,
                      float throw_charge_sec, MatchHudState& state, bool& wants_leave_match) {
    const ImVec2 vp_size = ImGui::GetMainViewport()->Size;
    const auto& snap_opt = net.latest_snapshot();
    const net::WorldSnapshotMsg* snap = snap_opt ? &(*snap_opt) : nullptr;

    const net::NetEntityState* local_state = nullptr;
    const SoldierDef* local_sdef = nullptr;
    bool offscreen_left_alert = false;
    bool offscreen_right_alert = false;
    for (const auto& s : soldiers) {
        if (!s.state) continue;
        if (s.state->owner_player_id == net.player_id()) {
            local_state = s.state;
            local_sdef = registry.find_soldier_by_id(s.state->content_id);
        }
        if (s.state->downed || s.state->pinned) {
            if (s.visual_pos.x < camera.x + 40.0f) offscreen_left_alert = true;
            if (s.visual_pos.x > camera.x + kVirtualWidth - 40.0f) offscreen_right_alert = true;
        }
    }

    draw_objective_banner(vp_size, active_mode, snap);
    draw_match_stats(vp_size, match_id, net, snap);
    draw_squad_panel(registry, net, soldiers);

    // Bottom-Left Loadout Panel
    if (local_state && local_sdef) {
        ImGui::SetNextWindowPos(ImVec2(16.0f, vp_size.y - 16.0f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.78f);
        ImGui::Begin("##LoadoutHUD", nullptr, kHudFlags);

        const WeaponDef* wdef = registry.find_weapon(
            local_state->using_sidearm ? local_sdef->sidearm_weapon_id : local_sdef->primary_weapon_id);
        if (wdef) {
            if (draw_hud_icon(get_icon(textures, "media/ui/weapon_" + wdef->id + ".png"), 30.0f)) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::AlignTextToFramePadding();
            }
        }
        ImGui::Text("Weapon [Q]: %s", wdef ? wdef->display_name.c_str() : "Weapon");

        const bool low_ammo =
            wdef && static_cast<float>(local_state->mag_ammo) <= static_cast<float>(wdef->magazine_capacity) * 0.25f;
        const std::string reserve_str =
            local_state->reserve_ammo < 0 ? "INF" : std::to_string(local_state->reserve_ammo);

        ImGui::SetWindowFontScale(1.6f);
        if (low_ammo) {
            ImGui::TextColored(ImVec4(1.0f, 0.30f, 0.30f, 1.0f), "%d / %s",
                               static_cast<int>(local_state->mag_ammo), reserve_str.c_str());
        } else {
            ImGui::Text("%d / %s", static_cast<int>(local_state->mag_ammo), reserve_str.c_str());
        }
        ImGui::SetWindowFontScale(1.0f);

        if (local_state->mag_ammo == 0) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.20f, 1.0f), "Press R to reload");
        }

        const TextureEntry* item_icon = nullptr;
        if (local_state->consumable == net::NetConsumableKind::Medkit) {
            item_icon = get_icon(textures, "media/pickups/medkit.png");
        } else if (local_state->consumable == net::NetConsumableKind::PainPills) {
            item_icon = get_icon(textures, "media/pickups/pain_pills.png");
        }
        if (draw_hud_icon(item_icon, 22.0f)) {
            ImGui::SameLine(0.0f, 6.0f);
        }
        ImGui::Text("Item [H]: %s", std::string(net::net_consumable_name(local_state->consumable)).c_str());

        const char* shove_status = local_state->shove_cooldown <= 0.05f ? "READY" : "Cooling";
        if (local_sdef->signature_skill_id == "airstrike") {
            const std::string strike_status =
                local_state->skill_cooldown <= 0.05f
                    ? "READY"
                    : (std::to_string(static_cast<int>(local_state->skill_cooldown) + 1) + "s");
            if (draw_hud_icon(get_icon(textures, "media/projectiles/airstrike_bomb.png"), 22.0f)) {
                ImGui::SameLine(0.0f, 6.0f);
            }
            ImGui::Text("Airstrike [G]: %s  |  Shove [K/F]: %s", strike_status.c_str(), shove_status);
        } else {
            ImGui::TextUnformatted("Grenades [G | Tab/C]:");
            ImGui::SameLine(0.0f, 6.0f);
            if (draw_hud_icon(get_icon(textures, "media/projectiles/frag_grenade.png"), 20.0f)) {
                ImGui::SameLine(0.0f, 4.0f);
            }
            const ImVec4 frag_col = !local_state->selected_smoke ? ImVec4(1.0f, 0.92f, 0.45f, 1.0f)
                                                                 : ImVec4(0.75f, 0.78f, 0.82f, 1.0f);
            ImGui::TextColored(frag_col, "%s%u", !local_state->selected_smoke ? ">" : "",
                               static_cast<unsigned>(local_state->frag_grenades));
            ImGui::SameLine(0.0f, 10.0f);
            if (draw_hud_icon(get_icon(textures, "media/projectiles/smoke_grenade.png"), 20.0f)) {
                ImGui::SameLine(0.0f, 4.0f);
            }
            const ImVec4 smoke_col = local_state->selected_smoke ? ImVec4(0.65f, 0.88f, 1.0f, 1.0f)
                                                                 : ImVec4(0.75f, 0.78f, 0.82f, 1.0f);
            ImGui::TextColored(smoke_col, "%s%u", local_state->selected_smoke ? ">" : "",
                               static_cast<unsigned>(local_state->smoke_grenades));
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::Text("|  Shove [K/F]: %s", shove_status);
        }
        ImGui::End();
    }

    // Bottom-Right Tiny Hint
    ImGui::SetNextWindowPos(ImVec2(vp_size.x - 16.0f, vp_size.y - 16.0f), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.65f);
    ImGui::Begin("##HudHint", nullptr, kHudFlags);
    ImGui::TextDisabled("ESC / P: Pause   |   F1: Dev Tools");
    ImGui::End();

    draw_offscreen_alerts(vp_size, offscreen_left_alert, offscreen_right_alert);

    if (snap && snap->paused && !snap->match_over) {
        draw_pause_overlay(vp_size, audio, net, *snap, wants_leave_match);
    }
    if (snap && snap->match_over) {
        draw_match_over_overlay(active_mode, net, *snap, wants_leave_match);
    }
    if (charging_throw) {
        draw_throw_charge_bar("##MpThrowCharge", throw_charge_sec, kMaxThrowChargeSec);
    }
    if (state.show_inspector) {
        draw_inspector_window(registry, renderer, audio, net, camera, active_mode, state, wants_leave_match);
    }
}

} // namespace undying::client::ui
