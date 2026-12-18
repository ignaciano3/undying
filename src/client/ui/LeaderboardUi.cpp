#include "ui/LeaderboardUi.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace undying::client::ui {

void draw_mode_leaderboard_tables(const char* id_prefix, const char* time_title, const net::ModeLeaderboards& mlb) {
    auto draw_board = [id_prefix](const char* title, const std::vector<net::LeaderboardEntry>& list, int kind) {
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
}

void draw_audio_controls(AudioManager& audio) {
    bool muted = audio.muted();
    if (ImGui::Checkbox("Mute Audio", &muted)) {
        audio.set_muted(muted);
    }
    float music_v = audio.music_volume();
    if (ImGui::SliderFloat("Music Volume", &music_v, 0.0f, 1.0f)) {
        audio.set_music_volume(music_v);
    }
    float sfx_v = audio.sfx_volume();
    if (ImGui::SliderFloat("SFX Volume", &sfx_v, 0.0f, 1.0f)) {
        audio.set_sfx_volume(sfx_v);
    }
}

void draw_throw_charge_bar(const char* window_id, float charge_sec, float max_charge_sec) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(ImVec2(center.x - 110.0f, center.y + 180.0f), ImGuiCond_Always);
    ImGui::Begin(window_id, nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
    ImGui::TextUnformatted("Grenade Throw Charge");
    const float frac = max_charge_sec > 0.0f ? std::clamp(charge_sec / max_charge_sec, 0.0f, 1.0f) : 0.0f;
    ImGui::ProgressBar(frac, ImVec2(200.0f, 16.0f));
    ImGui::End();
}

} // namespace undying::client::ui
