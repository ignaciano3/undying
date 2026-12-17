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

    SECTION("Maps, chunks, and music playlists load properly") {
        REQUIRE(reg_a.find_map("war_street_arena") != nullptr);
        REQUIRE(reg_a.chunks().size() >= 3);
        REQUIRE(reg_a.audio_config().playlists.contains("menu"));
        REQUIRE_FALSE(reg_a.audio_config().playlists.at("menu").tracks.empty());
    }
}
