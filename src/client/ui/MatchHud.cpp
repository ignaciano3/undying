#include "ui/MatchHud.hpp"

#include "render/SceneVisuals.hpp"
#include "ui/LeaderboardUi.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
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

enum class SlotVectorIcon {
    None,
    EmptyHeal,
    Shove,
};

struct HudSlotSpec {
    const char* keycap = "";
    const char* caption = "";
    const TextureEntry* icon = nullptr;
    SlotVectorIcon vector_icon = SlotVectorIcon::None;
    const char* badge_text = "";
    ImU32 badge_col = IM_COL32(235, 240, 246, 255);
    const char* cooldown_text = "";
    float cooldown_frac = 0.0f;
    float charge_frac = 0.0f;
    ImU32 border_col = IM_COL32(110, 120, 134, 180);
    float border_thickness = 1.2f;
    ImU32 icon_tint = IM_COL32(255, 255, 255, 255);
    ImU32 caption_col = IM_COL32(175, 185, 198, 220);
    bool highlighted = false;
    bool dimmed = false;
};

struct LoadoutHudIcons {
    const TextureEntry* weapon = nullptr;
    const TextureEntry* item = nullptr;
    const TextureEntry* frag = nullptr;
    const TextureEntry* smoke = nullptr;
    const TextureEntry* airstrike = nullptr;
};

void draw_empty_heal_icon(ImDrawList* dl, ImVec2 center, float radius, ImU32 col) {
    const float arm = radius * 0.85f;
    const float half_thick = radius * 0.17f;
    dl->AddRectFilled(ImVec2(center.x - half_thick, center.y - arm),
                      ImVec2(center.x + half_thick, center.y + arm), col, 2.0f);
    dl->AddRectFilled(ImVec2(center.x - arm, center.y - half_thick),
                      ImVec2(center.x + arm, center.y + half_thick), col, 2.0f);
}

void draw_shove_icon(ImDrawList* dl, ImVec2 center, float radius, ImU32 col) {
    const float bar_half_h = radius * 0.575f;
    dl->AddRectFilled(ImVec2(center.x - radius * 0.65f, center.y - bar_half_h),
                      ImVec2(center.x - radius * 0.30f, center.y + bar_half_h), col, 2.0f);

    const float chev_h = radius * 0.46f;
    const float x1 = center.x + radius * 0.12f;
    const float dx1 = radius * 0.30f;
    dl->AddLine(ImVec2(x1 - dx1, center.y - chev_h), ImVec2(x1, center.y), col, 2.4f);
    dl->AddLine(ImVec2(x1, center.y), ImVec2(x1 - dx1, center.y + chev_h), col, 2.4f);

    const float x2 = center.x + radius * 0.56f;
    const float dx2 = radius * 0.24f;
    const float chev_h2 = radius * 0.38f;
    dl->AddLine(ImVec2(x2 - dx2, center.y - chev_h2), ImVec2(x2, center.y), col, 1.8f);
    dl->AddLine(ImVec2(x2, center.y), ImVec2(x2 - dx2, center.y + chev_h2), col, 1.8f);
}

void draw_hud_slot(const HudSlotSpec& slot, float slot_size = 62.0f) {
    ImGui::Dummy(ImVec2(slot_size, slot_size + 18.0f));
    const ImVec2 box_min = ImGui::GetItemRectMin();
    const ImVec2 box_max(box_min.x + slot_size, box_min.y + slot_size);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const ImU32 bg_col = slot.highlighted
                             ? IM_COL32(34, 43, 56, 238)
                             : (slot.dimmed ? IM_COL32(15, 18, 24, 165) : IM_COL32(22, 27, 36, 222));
    dl->AddRectFilled(box_min, box_max, bg_col, 6.0f);

    const ImVec2 icon_center(box_min.x + slot_size * 0.5f, box_min.y + slot_size * 0.55f);
    if (slot.icon && slot.icon->texture && slot.icon->width > 0 && slot.icon->height > 0) {
        const float max_dim = 30.0f;
        const float iw = static_cast<float>(slot.icon->width);
        const float ih = static_cast<float>(slot.icon->height);
        const float scale = std::min(max_dim / iw, max_dim / ih);
        const float dw = iw * scale;
        const float dh = ih * scale;
        const ImVec2 p0(icon_center.x - dw * 0.5f, icon_center.y - dh * 0.5f);
        const ImVec2 p1(icon_center.x + dw * 0.5f, icon_center.y + dh * 0.5f);
        const ImTextureID tid = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(slot.icon->texture));
        dl->AddImage(tid, p0, p1, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), slot.icon_tint);
    } else if (slot.vector_icon == SlotVectorIcon::EmptyHeal) {
        draw_empty_heal_icon(dl, icon_center, 12.0f, slot.icon_tint);
    } else if (slot.vector_icon == SlotVectorIcon::Shove) {
        draw_shove_icon(dl, icon_center, 13.0f, slot.icon_tint);
    }

    if (slot.cooldown_frac > 0.001f) {
        const float cd_h = (slot_size - 2.0f) * std::clamp(slot.cooldown_frac, 0.0f, 1.0f);
        const float cd_top = box_max.y - 1.0f - cd_h;
        dl->AddRectFilled(ImVec2(box_min.x + 1.0f, cd_top), ImVec2(box_max.x - 1.0f, box_max.y - 1.0f),
                          IM_COL32(8, 10, 14, 175), 5.0f);
        dl->AddLine(ImVec2(box_min.x + 2.0f, cd_top), ImVec2(box_max.x - 2.0f, cd_top),
                    IM_COL32(215, 228, 245, 165), 1.5f);
    }

    if (slot.charge_frac > 0.001f) {
        const float bar_w = (slot_size - 6.0f) * std::clamp(slot.charge_frac, 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(box_min.x + 3.0f, box_max.y - 6.0f),
                          ImVec2(box_min.x + 3.0f + bar_w, box_max.y - 2.0f), slot.border_col, 2.0f);
    }

    dl->AddRect(box_min, box_max, slot.border_col, 6.0f, 0, slot.border_thickness);

    if (slot.keycap && slot.keycap[0] != '\0') {
        const ImVec2 key_sz = ImGui::CalcTextSize(slot.keycap);
        const ImVec2 kp0(box_min.x + 3.0f, box_min.y + 3.0f);
        const ImVec2 kp1(kp0.x + key_sz.x + 6.0f, kp0.y + key_sz.y + 1.0f);
        const ImU32 kp_bg = slot.highlighted ? IM_COL32(44, 56, 74, 245) : IM_COL32(14, 17, 22, 220);
        const ImU32 kp_fg = slot.highlighted ? IM_COL32(250, 252, 255, 255) : IM_COL32(175, 186, 200, 215);
        dl->AddRectFilled(kp0, kp1, kp_bg, 3.0f);
        dl->AddRect(kp0, kp1, IM_COL32(95, 110, 130, 160), 3.0f);
        dl->AddText(ImVec2(kp0.x + 3.0f, kp0.y + 0.5f), kp_fg, slot.keycap);
    }

    if (slot.badge_text && slot.badge_text[0] != '\0') {
        const ImVec2 badge_sz = ImGui::CalcTextSize(slot.badge_text);
        const ImVec2 bp1(box_max.x - 3.0f, box_max.y - 3.0f);
        const ImVec2 bp0(bp1.x - badge_sz.x - 6.0f, bp1.y - badge_sz.y - 2.0f);
        dl->AddRectFilled(bp0, bp1, IM_COL32(10, 12, 16, 225), 3.0f);
        dl->AddText(ImVec2(bp0.x + 3.0f, bp0.y + 1.0f), slot.badge_col, slot.badge_text);
    }

    if (slot.cooldown_text && slot.cooldown_text[0] != '\0') {
        ImFont* font = ImGui::GetFont();
        const float cd_font_size = ImGui::GetFontSize() * 1.25f;
        const ImVec2 cd_sz = font->CalcTextSizeA(cd_font_size, FLT_MAX, 0.0f, slot.cooldown_text);
        const ImVec2 cd_pos(box_min.x + (slot_size - cd_sz.x) * 0.5f, box_min.y + (slot_size - cd_sz.y) * 0.5f);
        dl->AddText(font, cd_font_size, ImVec2(cd_pos.x + 1.0f, cd_pos.y + 1.0f), IM_COL32(0, 0, 0, 220),
                    slot.cooldown_text);
        dl->AddText(font, cd_font_size, cd_pos, IM_COL32(255, 245, 225, 255), slot.cooldown_text);
    }

    if (slot.caption && slot.caption[0] != '\0') {
        const ImVec2 cap_sz = ImGui::CalcTextSize(slot.caption);
        dl->AddText(ImVec2(box_min.x + (slot_size - cap_sz.x) * 0.5f, box_max.y + 3.0f), slot.caption_col,
                    slot.caption);
    }
}

void draw_loadout_panel(const ImVec2& vp_size, const ContentRegistry& registry, const net::NetEntityState& st,
                        const SoldierDef& sdef, const WeaponDef* wdef, const LoadoutHudIcons& icons,
                        bool charging_throw, float throw_charge_sec) {
    const bool is_airstrike = (sdef.signature_skill_id == "airstrike");

    ImGui::SetNextWindowPos(ImVec2(16.0f, vp_size.y - 16.0f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.82f);
    ImGui::Begin("##LoadoutHUD", nullptr, kHudFlags);

    // Row 1: Weapon & Ammo Header
    if (draw_hud_icon(icons.weapon, 26.0f)) {
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::AlignTextToFramePadding();
    }
    ImGui::TextUnformatted(wdef ? wdef->display_name.c_str() : "Weapon");
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::TextColored(st.using_sidearm ? ImVec4(0.55f, 0.85f, 1.0f, 1.0f) : ImVec4(0.76f, 0.82f, 0.88f, 1.0f),
                       "[Q] %s", st.using_sidearm ? "2/2" : "1/2");

    const float ammo_frac =
        wdef ? std::clamp(static_cast<float>(st.mag_ammo) / static_cast<float>(std::max(1, wdef->magazine_capacity)),
                          0.0f, 1.0f)
             : 0.0f;
    const bool low_ammo = wdef && ammo_frac <= 0.25f;
    const std::string reserve_str = st.reserve_ammo < 0 ? "INF" : std::to_string(st.reserve_ammo);

    ImGui::SetWindowFontScale(1.55f);
    if (low_ammo) {
        ImGui::TextColored(ImVec4(1.0f, 0.30f, 0.30f, 1.0f), "%d / %s", static_cast<int>(st.mag_ammo),
                           reserve_str.c_str());
    } else {
        ImGui::Text("%d / %s", static_cast<int>(st.mag_ammo), reserve_str.c_str());
    }
    ImGui::SetWindowFontScale(1.0f);

    if (st.mag_ammo == 0) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.20f, 1.0f), "Press R to reload");
    }

    const float bar_w = is_airstrike ? 210.0f : 272.0f;
    ImGui::Dummy(ImVec2(bar_w, 6.0f));
    {
        const ImVec2 b0 = ImGui::GetItemRectMin();
        const ImVec2 b1(b0.x + bar_w, b0.y + 5.0f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(b0, b1, IM_COL32(18, 22, 28, 220), 2.5f);
        if (ammo_frac > 0.001f) {
            const ImU32 fill_col = ammo_frac <= 0.25f
                                       ? IM_COL32(235, 72, 72, 255)
                                       : (ammo_frac <= 0.50f ? IM_COL32(238, 185, 62, 255)
                                                             : IM_COL32(78, 212, 168, 255));
            dl->AddRectFilled(b0, ImVec2(b0.x + bar_w * ammo_frac, b1.y), fill_col, 2.5f);
        }
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    // Row 2: Hotbar Slots
    HudSlotSpec item_slot;
    item_slot.keycap = "H";
    if (st.consumable == net::NetConsumableKind::Medkit) {
        item_slot.icon = icons.item;
        item_slot.caption = "Medkit";
        item_slot.border_col = IM_COL32(95, 220, 125, 235);
        item_slot.border_thickness = 1.6f;
        item_slot.caption_col = IM_COL32(215, 235, 220, 240);
    } else if (st.consumable == net::NetConsumableKind::PainPills) {
        item_slot.icon = icons.item;
        item_slot.caption = "Pills";
        item_slot.border_col = IM_COL32(95, 200, 245, 235);
        item_slot.border_thickness = 1.6f;
        item_slot.caption_col = IM_COL32(210, 232, 245, 240);
    } else {
        item_slot.vector_icon = SlotVectorIcon::EmptyHeal;
        item_slot.caption = "Heal";
        item_slot.dimmed = true;
        item_slot.icon_tint = IM_COL32(130, 145, 160, 85);
        item_slot.border_col = IM_COL32(82, 92, 106, 125);
        item_slot.caption_col = IM_COL32(130, 140, 152, 155);
    }
    draw_hud_slot(item_slot);

    ImGui::SameLine(0.0f, 10.0f);

    char cd_buf[16]{};
    char frag_buf[16]{};
    char smoke_buf[16]{};
    if (is_airstrike) {
        const bool ready = (st.skill_cooldown <= 0.05f);
        HudSlotSpec strike_slot;
        strike_slot.keycap = "G";
        strike_slot.caption = "Strike";
        strike_slot.icon = icons.airstrike;
        if (ready) {
            strike_slot.highlighted = true;
            strike_slot.border_col = IM_COL32(255, 185, 65, 255);
            strike_slot.border_thickness = 2.0f;
            strike_slot.caption_col = IM_COL32(250, 230, 185, 245);
        } else {
            const float max_cd = std::max(0.1f, sdef.skill_cooldown_sec);
            std::snprintf(cd_buf, sizeof(cd_buf), "%ds", static_cast<int>(std::ceil(st.skill_cooldown)));
            strike_slot.dimmed = true;
            strike_slot.icon_tint = IM_COL32(170, 175, 185, 115);
            strike_slot.cooldown_frac = std::clamp(st.skill_cooldown / max_cd, 0.0f, 1.0f);
            strike_slot.cooldown_text = cd_buf;
            strike_slot.border_col = IM_COL32(115, 105, 90, 165);
            strike_slot.caption_col = IM_COL32(155, 150, 140, 180);
        }
        draw_hud_slot(strike_slot);
    } else {
        const float charge_frac = charging_throw ? std::clamp(throw_charge_sec / kMaxThrowChargeSec, 0.0f, 1.0f) : 0.0f;

        {
            const bool selected = !st.selected_smoke;
            const bool has_any = st.frag_grenades > 0;
            if (has_any) {
                std::snprintf(frag_buf, sizeof(frag_buf), "x%u", static_cast<unsigned>(st.frag_grenades));
            } else {
                std::snprintf(frag_buf, sizeof(frag_buf), "0");
            }
            HudSlotSpec frag_slot;
            frag_slot.keycap = selected ? "G" : "Tab";
            frag_slot.caption = "Frag";
            frag_slot.icon = icons.frag;
            frag_slot.badge_text = frag_buf;
            frag_slot.badge_col = has_any ? (selected ? IM_COL32(255, 235, 170, 255) : IM_COL32(220, 226, 234, 225))
                                          : IM_COL32(190, 105, 105, 200);
            frag_slot.highlighted = selected;
            frag_slot.dimmed = !has_any && !selected;
            frag_slot.border_col = selected ? IM_COL32(250, 208, 82, 255) : IM_COL32(95, 105, 118, 145);
            frag_slot.border_thickness = selected ? 2.0f : 1.1f;
            frag_slot.icon_tint =
                has_any ? (selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(215, 220, 228, 165))
                        : IM_COL32(150, 155, 165, 85);
            frag_slot.caption_col = selected ? IM_COL32(250, 232, 175, 245) : IM_COL32(155, 165, 178, 185);
            frag_slot.charge_frac = selected ? charge_frac : 0.0f;
            draw_hud_slot(frag_slot);
        }

        ImGui::SameLine(0.0f, 4.0f);

        {
            const bool selected = st.selected_smoke;
            const bool has_any = st.smoke_grenades > 0;
            if (has_any) {
                std::snprintf(smoke_buf, sizeof(smoke_buf), "x%u", static_cast<unsigned>(st.smoke_grenades));
            } else {
                std::snprintf(smoke_buf, sizeof(smoke_buf), "0");
            }
            HudSlotSpec smoke_slot;
            smoke_slot.keycap = selected ? "G" : "Tab";
            smoke_slot.caption = "Smoke";
            smoke_slot.icon = icons.smoke;
            smoke_slot.badge_text = smoke_buf;
            smoke_slot.badge_col = has_any ? (selected ? IM_COL32(185, 235, 255, 255) : IM_COL32(220, 226, 234, 225))
                                           : IM_COL32(190, 105, 105, 200);
            smoke_slot.highlighted = selected;
            smoke_slot.dimmed = !has_any && !selected;
            smoke_slot.border_col = selected ? IM_COL32(110, 215, 255, 255) : IM_COL32(95, 105, 118, 145);
            smoke_slot.border_thickness = selected ? 2.0f : 1.1f;
            smoke_slot.icon_tint =
                has_any ? (selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(215, 220, 228, 165))
                        : IM_COL32(150, 155, 165, 85);
            smoke_slot.caption_col = selected ? IM_COL32(185, 230, 250, 245) : IM_COL32(155, 165, 178, 185);
            smoke_slot.charge_frac = selected ? charge_frac : 0.0f;
            draw_hud_slot(smoke_slot);
        }
    }

    ImGui::SameLine(0.0f, 10.0f);

    {
        const bool ready = (st.shove_cooldown <= 0.05f);
        HudSlotSpec shove_slot;
        shove_slot.keycap = "K/F";
        shove_slot.caption = "Shove";
        shove_slot.vector_icon = SlotVectorIcon::Shove;
        if (ready) {
            shove_slot.border_col = IM_COL32(180, 210, 240, 225);
            shove_slot.border_thickness = 1.5f;
            shove_slot.icon_tint = IM_COL32(230, 242, 255, 245);
            shove_slot.caption_col = IM_COL32(215, 228, 242, 240);
        } else {
            const float max_cd = std::max(0.05f, registry.gameplay_config().shove_cooldown_sec);
            shove_slot.dimmed = true;
            shove_slot.icon_tint = IM_COL32(155, 168, 182, 115);
            shove_slot.cooldown_frac = std::clamp(st.shove_cooldown / max_cd, 0.0f, 1.0f);
            shove_slot.border_col = IM_COL32(95, 108, 124, 150);
            shove_slot.caption_col = IM_COL32(145, 155, 168, 175);
        }
        draw_hud_slot(shove_slot);
    }

    ImGui::End();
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

void draw_match_over_overlay(const ImVec2& vp_size, net::GameMode active_mode, NetworkClient& net,
                             const net::WorldSnapshotMsg& snap, float defeat_cinematic_elapsed,
                             bool& wants_leave_match) {
    const bool defeat_cinematic = (!snap.victory && defeat_cinematic_elapsed >= 0.0f);
    float alpha = 1.0f;
    if (defeat_cinematic) {
        constexpr float kFadeDelaySec = 0.85f;
        constexpr float kFadeDurationSec = 0.65f;
        alpha = std::clamp((defeat_cinematic_elapsed - kFadeDelaySec) / kFadeDurationSec, 0.0f, 1.0f);
        if (alpha <= 0.01f) {
            return;
        }
    }

    const auto& res = net.match_result();
    const bool is_survival = (active_mode == net::GameMode::Survival);
    if (defeat_cinematic) {
        ImGui::SetNextWindowPos(ImVec2(vp_size.x * 0.5f, std::max(24.0f, vp_size.y * 0.04f)), ImGuiCond_Always,
                                ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.84f);
    } else {
        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowBgAlpha(0.94f);
    }
    ImGui::SetNextWindowSize(ImVec2(760.0f, 0.0f), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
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
    ImGui::PopStyleVar();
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
                      float throw_charge_sec, MatchHudState& state, bool& wants_leave_match,
                      float defeat_cinematic_elapsed) {
    const ImVec2 vp_size = ImGui::GetMainViewport()->Size;
    const auto& snap_opt = net.latest_snapshot();
    const net::WorldSnapshotMsg* snap = snap_opt ? &(*snap_opt) : nullptr;

    if (snap && snap->match_over) {
        draw_match_over_overlay(vp_size, active_mode, net, *snap, defeat_cinematic_elapsed, wants_leave_match);
        if (state.show_inspector) {
            draw_inspector_window(registry, renderer, audio, net, camera, active_mode, state, wants_leave_match);
        }
        return;
    }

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
        const WeaponDef* wdef = registry.find_weapon(
            local_state->using_sidearm ? local_sdef->sidearm_weapon_id : local_sdef->primary_weapon_id);
        LoadoutHudIcons icons;
        if (wdef) {
            icons.weapon = get_icon(textures, "media/ui/weapon_" + wdef->id + ".png");
        }
        if (local_state->consumable == net::NetConsumableKind::Medkit) {
            icons.item = get_icon(textures, "media/pickups/medkit.png");
        } else if (local_state->consumable == net::NetConsumableKind::PainPills) {
            icons.item = get_icon(textures, "media/pickups/pain_pills.png");
        }
        if (local_sdef->signature_skill_id == "airstrike") {
            icons.airstrike = get_icon(textures, "media/projectiles/airstrike_bomb.png");
        } else {
            icons.frag = get_icon(textures, "media/projectiles/frag_grenade.png");
            icons.smoke = get_icon(textures, "media/projectiles/smoke_grenade.png");
        }
        draw_loadout_panel(vp_size, registry, *local_state, *local_sdef, wdef, icons, charging_throw,
                           throw_charge_sec);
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
    if (charging_throw) {
        draw_throw_charge_bar("##MpThrowCharge", throw_charge_sec, kMaxThrowChargeSec);
    }
    if (state.show_inspector) {
        draw_inspector_window(registry, renderer, audio, net, camera, active_mode, state, wants_leave_match);
    }
}

} // namespace undying::client::ui
