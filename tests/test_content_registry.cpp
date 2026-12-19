#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "content/ContentRegistry.hpp"

#include <filesystem>
#include <unordered_set>

using namespace undying;

TEST_CASE("ContentRegistry loads all modular YAML manifests deterministically", "[content]") {
    const std::filesystem::path config_dir = UNDYING_TEST_CONFIG_DIR;

    ContentRegistry reg_a;
    ContentRegistry reg_b;
    REQUIRE_NOTHROW(reg_a.load_from_directory(config_dir));
    REQUIRE_NOTHROW(reg_b.load_from_directory(config_dir));

    REQUIRE(reg_a.manifest_hash() != 0);
    REQUIRE(reg_a.manifest_hash() == reg_b.manifest_hash());

    SECTION("All 3 baseline soldiers and 4 weapons are registered") {
        REQUIRE(reg_a.soldiers().size() == 3);
        REQUIRE(reg_a.weapons().size() == 4);

        const auto* idf = reg_a.find_soldier("idf");
        const auto* p90 = reg_a.find_soldier("p90");
        const auto* scout = reg_a.find_soldier("scout");
        REQUIRE(idf != nullptr);
        REQUIRE(p90 != nullptr);
        REQUIRE(scout != nullptr);

        REQUIRE(p90->signature_skill_id == "airstrike");
        const auto* scout_rifle = reg_a.find_weapon(scout->primary_weapon_id);
        REQUIRE(scout_rifle != nullptr);
        REQUIRE(scout_rifle->pierces_targets);
        REQUIRE(scout_rifle->pierces_frontal_guard);

        const auto* sidearm = reg_a.find_weapon(idf->sidearm_weapon_id);
        REQUIRE(sidearm != nullptr);
        REQUIRE(sidearm->max_reserve_ammo < 0); // Infinite reserve
    }

    SECTION("Projectile definitions load from YAML") {
        const auto* frag = reg_a.find_projectile("frag_grenade");
        const auto* smoke = reg_a.find_projectile("smoke_grenade");
        const auto* airstrike = reg_a.find_projectile("airstrike_bomb");
        const auto* venom = reg_a.find_projectile("venom_ball");
        REQUIRE(frag != nullptr);
        REQUIRE(smoke != nullptr);
        REQUIRE(airstrike != nullptr);
        REQUIRE(venom != nullptr);
        REQUIRE(reg_a.projectiles().size() == 4);

        REQUIRE(frag->damage == Catch::Approx(65.0f));
        REQUIRE(frag->blast_radius_x == Catch::Approx(220.0f));
        REQUIRE(frag->blast_radius_y == Catch::Approx(95.0f));
        REQUIRE(frag->visual_color[0] == 150);
        REQUIRE(smoke->damage == Catch::Approx(0.0f));
        REQUIRE(smoke->hazard_duration_sec == Catch::Approx(8.0f));
        REQUIRE(airstrike->damage == Catch::Approx(110.0f));
        REQUIRE(airstrike->airstrike_count == 6);
        REQUIRE(venom->blast_radius_x == Catch::Approx(68.0f));
        REQUIRE(venom->hazard_dps == Catch::Approx(12.0f));
    }

    SECTION("All 5 infected archetypes are registered with Normal/Uncommon/Rare categories") {
        REQUIRE(reg_a.enemies().size() == 5);
        const auto* zombie = reg_a.find_enemy("zombie");
        const auto* jumper = reg_a.find_enemy("jumper");
        const auto* spear = reg_a.find_enemy("spear");
        const auto* venom = reg_a.find_enemy("venom");
        const auto* witch = reg_a.find_enemy("witch");
        REQUIRE(zombie != nullptr);
        REQUIRE(jumper != nullptr);
        REQUIRE(spear != nullptr);
        REQUIRE(venom != nullptr);
        REQUIRE(witch != nullptr);

        REQUIRE(zombie->category == EnemyCategory::Normal);
        REQUIRE_FALSE(zombie->is_special());
        REQUIRE_FALSE(zombie->is_boss());

        REQUIRE(spear->category == EnemyCategory::Uncommon);
        REQUIRE(spear->is_special());
        REQUIRE_FALSE(spear->is_boss());
        REQUIRE(jumper->category == EnemyCategory::Uncommon);
        REQUIRE(jumper->is_special());
        REQUIRE_FALSE(jumper->is_boss());

        REQUIRE(venom->category == EnemyCategory::Rare);
        REQUIRE(venom->is_special());
        REQUIRE_FALSE(venom->is_boss());
        REQUIRE(witch->category == EnemyCategory::Rare);
        REQUIRE(witch->is_special());
        REQUIRE_FALSE(witch->is_boss());

        REQUIRE(parse_enemy_category("normal") == EnemyCategory::Normal);
        REQUIRE(parse_enemy_category("uncommon") == EnemyCategory::Uncommon);
        REQUIRE(parse_enemy_category("rare") == EnemyCategory::Rare);
        REQUIRE(parse_enemy_category("boss") == EnemyCategory::Boss);
        REQUIRE_FALSE(parse_enemy_category("unknown").has_value());
        REQUIRE(enemy_category_name(EnemyCategory::Boss) == "boss");

        EnemyDef future_boss;
        future_boss.category = EnemyCategory::Boss;
        REQUIRE(future_boss.is_special());
        REQUIRE(future_boss.is_boss());
    }

    SECTION("Maps, chunks, music playlists, and referenced media assets load properly") {
        const std::filesystem::path repo_root = config_dir.parent_path();
        REQUIRE(reg_a.maps().size() == 4);
        REQUIRE(reg_a.find_map("war_street_arena") != nullptr);
        REQUIRE(reg_a.find_map("war_industrial_arena") != nullptr);
        REQUIRE(reg_a.find_map("war_sunset_arena") != nullptr);
        REQUIRE(reg_a.find_map("war_night_arena") != nullptr);

        for (const auto& m : reg_a.maps()) {
            REQUIRE_FALSE(m.layers.empty());
            for (const auto& layer : m.layers) {
                REQUIRE(std::filesystem::exists(repo_root / layer.texture_bright));
                if (!layer.texture_pale.empty()) {
                    REQUIRE(std::filesystem::exists(repo_root / layer.texture_pale));
                }
            }
            for (const auto& obs : m.obstacles) {
                REQUIRE(std::filesystem::exists(repo_root / m.theme_dir / "Bright" / (obs.kind + ".png")));
            }
        }

        REQUIRE(reg_a.chunks().size() >= 3);
        const auto& playlists = reg_a.audio_config().playlists;
        REQUIRE(playlists.contains("menu"));
        REQUIRE_FALSE(playlists.contains("combat_calm"));
        REQUIRE_FALSE(std::filesystem::exists(repo_root / "media/music/combat_calm.mp3"));

        std::unordered_set<std::string> calm_ids;
        std::unordered_set<std::string> horde_ids;
        for (const auto& m : reg_a.maps()) {
            REQUIRE_FALSE(m.music_calm_playlist_id.empty());
            REQUIRE_FALSE(m.music_horde_playlist_id.empty());
            REQUIRE(m.music_calm_playlist_id != m.music_horde_playlist_id);
            REQUIRE(playlists.contains(m.music_calm_playlist_id));
            REQUIRE(playlists.contains(m.music_horde_playlist_id));
            REQUIRE(playlists.at(m.music_calm_playlist_id).tracks.front() == ("media/music/" + m.id + ".mp3"));
            calm_ids.insert(m.music_calm_playlist_id);
            horde_ids.insert(m.music_horde_playlist_id);
        }
        REQUIRE(calm_ids.size() == reg_a.maps().size());
        REQUIRE(horde_ids.size() == reg_a.maps().size());

        for (const auto& [_, pl] : playlists) {
            REQUIRE_FALSE(pl.tracks.empty());
            for (const auto& track : pl.tracks) {
                REQUIRE(std::filesystem::exists(repo_root / track));
            }
        }
        for (const auto& [_, sfx_path] : reg_a.audio_config().sfx_files) {
            REQUIRE(std::filesystem::exists(repo_root / sfx_path));
        }
    }

    SECTION("Difficulty presets and map threat load from YAML") {
        const auto& normal = reg_a.difficulty_preset(1);
        REQUIRE(normal.spawn_count_mult == Catch::Approx(1.25f));
        REQUIRE(normal.spawn_cooldown_mult == Catch::Approx(0.80f));
        REQUIRE(normal.hp_mult == Catch::Approx(1.0f));
        REQUIRE(normal.special_unlock_sec[0] == Catch::Approx(20.0f));

        const auto& easy = reg_a.difficulty_preset(0);
        REQUIRE(easy.spawn_count_mult == Catch::Approx(0.85f));
        REQUIRE(easy.loot_mult == Catch::Approx(1.25f));

        const auto& hard = reg_a.difficulty_preset(2);
        REQUIRE(hard.hp_mult == Catch::Approx(1.25f));
        REQUIRE(hard.witch_intro_progress == Catch::Approx(0.50f));

        const auto& nightmare = reg_a.difficulty_preset(3);
        REQUIRE(nightmare.spawn_count_mult == Catch::Approx(1.95f));
        REQUIRE(nightmare.hp_mult == Catch::Approx(1.55f));
        REQUIRE(nightmare.special_unlock_sec[0] == Catch::Approx(0.0f));
        REQUIRE(nightmare.witch_intro_progress == Catch::Approx(0.0f));
        REQUIRE(nightmare.loot_mult == Catch::Approx(0.60f));

        const DifficultyPreset defaults{};
        REQUIRE(defaults.hp_mult == Catch::Approx(1.0f)); // missing block -> Normal values
        REQUIRE(defaults.special_unlock_sec[0] == Catch::Approx(20.0f));

        REQUIRE(reg_a.find_map("war_street_arena")->threat.spawn_mult == Catch::Approx(1.00f));
        REQUIRE(reg_a.find_map("war_street_arena")->threat.loot_mult == Catch::Approx(1.00f));
        REQUIRE(reg_a.find_map("war_night_arena")->threat.spawn_mult == Catch::Approx(1.10f));
        REQUIRE(reg_a.find_map("war_night_arena")->threat.loot_mult == Catch::Approx(0.95f));
        REQUIRE(reg_a.find_map("war_industrial_arena")->threat.spawn_mult == Catch::Approx(1.25f));
        REQUIRE(reg_a.find_map("war_industrial_arena")->threat.loot_mult == Catch::Approx(0.85f));
        REQUIRE(reg_a.find_map("war_sunset_arena")->threat.spawn_mult == Catch::Approx(1.40f));
        REQUIRE(reg_a.find_map("war_sunset_arena")->threat.special_cap_mult == Catch::Approx(1.15f));
        REQUIRE(reg_a.find_map("war_sunset_arena")->threat.loot_mult == Catch::Approx(0.75f));

        REQUIRE(reg_a.maps()[0].id == "war_street_arena");
        REQUIRE(reg_a.maps()[1].id == "war_night_arena");
        REQUIRE(reg_a.maps()[2].id == "war_industrial_arena");
        REQUIRE(reg_a.maps()[3].id == "war_sunset_arena");
    }

    SECTION("Every map and chunk leaves a walkable corridor and maps carry chokepoints") {
        REQUIRE(reg_a.gameplay_config().min_depth_scale < 0.80f);
        REQUIRE(reg_a.gameplay_config().ammo_resupply_interval_sec == Catch::Approx(60.0f));
        for (const auto& m : reg_a.maps()) {
            REQUIRE((m.road_y_max - m.road_y_min) >= 340.0f);
            REQUIRE(largest_walkable_gap(m.width, m.road_y_min, m.road_y_max, m.obstacles) >= 50.0f);
            int bottom_obs = 0;
            for (const auto& o : m.obstacles) {
                if (o.y >= 1040.0f) {
                    ++bottom_obs;
                }
            }
            REQUIRE(bottom_obs >= 3);
        }
        for (const auto& c : reg_a.chunks()) {
            REQUIRE((c.road_y_max - c.road_y_min) >= 340.0f);
            REQUIRE(largest_walkable_gap(c.width, c.road_y_min, c.road_y_max, c.obstacles) >= 50.0f);
            if (c.role != "safe_room_start") {
                int bottom_obs = 0;
                for (const auto& o : c.obstacles) {
                    if (o.y >= 1040.0f) {
                        ++bottom_obs;
                    }
                }
                REQUIRE(bottom_obs >= 1);
            }
        }
        REQUIRE(reg_a.find_map("war_street_arena")->obstacles.size() == 10);
        REQUIRE(reg_a.find_map("war_night_arena")->obstacles.size() == 13);
        REQUIRE(reg_a.find_map("war_industrial_arena")->obstacles.size() == 14);
        REQUIRE(reg_a.find_map("war_sunset_arena")->obstacles.size() == 16);

        std::vector<ObstaclePlacement> blocking = {
            ObstaclePlacement{"crater", 3400.0f, 980.0f, 80.0f, 120.0f, false}};
        REQUIRE(largest_walkable_gap(5760.0f, 905.0f, 1055.0f, blocking) < 50.0f);
    }
}
