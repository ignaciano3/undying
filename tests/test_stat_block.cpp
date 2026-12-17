#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "stats/StatBlock.hpp"

using namespace undying;

TEST_CASE("StatBlock combines base, flat, and multiplicative modifiers cleanly", "[stats]") {
    StatBlock stats;
    stats.set_base(StatId::MaxHealth, 100.0f);
    stats.set_base(StatId::ReloadTime, 2.0f);

    REQUIRE(stats.evaluate(StatId::MaxHealth) == Catch::Approx(100.0f));

    // Future skill-tree node: +25 flat HP and +10% max HP
    stats.add_modifier({"skill_vitality_1", StatId::MaxHealth, ModifierSource::SkillNode, 25.0f, 1.10f});
    REQUIRE(stats.evaluate(StatId::MaxHealth) == Catch::Approx(137.5f));

    // Temporary buff: -20% reload time
    stats.add_modifier({"buff_adrenaline_reload", StatId::ReloadTime, ModifierSource::TemporaryBuff, 0.0f, 0.80f});
    REQUIRE(stats.evaluate(StatId::ReloadTime) == Catch::Approx(1.6f));

    // Removing temporary buffs leaves skill-tree nodes intact
    stats.remove_by_source(ModifierSource::TemporaryBuff);
    REQUIRE(stats.evaluate(StatId::ReloadTime) == Catch::Approx(2.0f));
    REQUIRE(stats.evaluate(StatId::MaxHealth) == Catch::Approx(137.5f));
}
