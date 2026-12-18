#pragma once

#include "audio/AudioManager.hpp"
#include "net/Protocol.hpp"

namespace undying::client::ui {

/// Renders a 3-column leaderboard grid (time metric, kills, bullets fired) with unique ImGui IDs.
void draw_mode_leaderboard_tables(const char* id_prefix, const char* time_title, const net::ModeLeaderboards& mlb);

/// Renders mute toggle and music/SFX volume sliders.
void draw_audio_controls(AudioManager& audio);

/// Renders a centered grenade throw-charge progress bar overlay.
void draw_throw_charge_bar(const char* window_id, float charge_sec, float max_charge_sec);

} // namespace undying::client::ui
