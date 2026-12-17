#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "content/ContentRegistry.hpp"

#include <filesystem>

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

    SECTION("All 5 infected archetypes are registered") {
        REQUIRE(reg_a.enemies().size() == 5);
        REQUIRE(reg_a.find_enemy("zombie") != nullptr);
        REQUIRE(reg_a.find_enemy("jumper") != nullptr);
        REQUIRE(reg_a.find_enemy("witch") != nullptr);
        REQUIRE(reg_a.find_enemy("spear") != nullptr);
        REQUIRE(reg_a.find_enemy("venom") != nullptr);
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
        REQUIRE(reg_a.audio_config().playlists.contains("menu"));
        for (const auto& [_, pl] : reg_a.audio_config().playlists) {
            REQUIRE_FALSE(pl.tracks.empty());
            for (const auto& track : pl.tracks) {
                REQUIRE(std::filesystem::exists(repo_root / track));
            }
        }
        for (const auto& [_, sfx_path] : reg_a.audio_config().sfx_files) {
            REQUIRE(std::filesystem::exists(repo_root / sfx_path));
        }
    }
}
