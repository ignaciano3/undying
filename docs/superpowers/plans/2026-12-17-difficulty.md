# Difficulty System Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make match difficulty real: player count, chosen difficulty, and map drive zombie count, strength, special timing, loot scarcity, and map chokepoints.

**Architecture:** A `Difficulty` enum travels in the create-match message. `config/gameplay.yaml` holds four presets; each map YAML holds a threat block. `MatchRoom` owns the combined per-spawn multipliers and loot scaling; `AIDirector` owns pressure formulas and the special unlock schedule. Maps sort by threat so selection reads easy→hard.

**Tech Stack:** ISO C++23, CMake, SDL3/ImGui client, yaml-cpp content registry, Catch2 tests, ENet protocol.

**Spec:** `docs/superpowers/specs/2026-12-17-difficulty-design.md`

## Global Constraints

- Every balance number lives in YAML; no difficulty constants in C++.
- `kProtocolVersion` becomes `7`.
- Difficulty is fixed at match creation; already-spawned zombies never change HP.
- HP formula: `def.max_health * preset.hp_mult * (1 + 0.15 * (players - 1)) * extra_mult`.
- Player count means **living** soldiers (bots included; downed/pinned count as living).
- Every map and chunk must leave a free road gap of at least `50.0` units at every sampled `x`.
- Map order: Ruined Boulevard → Moonlit Ruins → Ashen Industrial → Sunset Plaza.
- Nightmare unlocks all special tiers and the Witch at `elapsed_sec = 0`.
- Normal + Ruined Boulevard + 1 player stays within ±10% of current spawn counts/cadence.
- Tests run headless: `ctest --test-dir build --output-on-failure`.

## Review Focus

- Partial or missing `difficulty:` block in `gameplay.yaml` must boot with Normal defaults, not crash or zero out spawns.
- A client on protocol v6 must be rejected at handshake, not misinterpret difficulty bytes.
- Pickup scaling on a 0- or 1-item candidate list must not divide by zero or drop the only item.
- A squad where every soldier dies mid-match must still clamp player count to 1 for spawn math.
- 4-player Nightmare Sunset Plaza must not blow the tick budget (idle roster capped at 80, special cap at 8).

---

### Task 1: Difficulty enum and wire format

**Files:**
- Modify: `src/common/net/Protocol.hpp` (version line 14, enums ~45, structs ~208–266)
- Modify: `src/common/net/Protocol.cpp` (`encode/decode_match_list`, `encode/decode_create_match_req`, `encode/decode_lobby_state`)
- Test: `tests/test_protocol.cpp`

**Interfaces:**
- Consumes: nothing.
- Produces:
  - `enum class undying::net::Difficulty : std::uint8_t { Easy = 0, Normal = 1, Hard = 2, Nightmare = 3 };`
  - `constexpr std::string_view undying::net::difficulty_name(Difficulty) noexcept;`
  - `CreateMatchReq::difficulty`, `MatchSummary::difficulty`, `LobbyStateMsg::difficulty` (all `Difficulty`, default `Normal`, appended as last struct field and last wire field).

- [ ] **Step 1: Write the failing test**

Append to the existing "MatchListMsg, CreateMatchReq, JoinMatchReq, LobbyStateMsg round-trip" section in `tests/test_protocol.cpp`:

```cpp
const CreateMatchReq dcreq{GameMode::Campaign, "war_sunset_arena", 7, "idf", Difficulty::Nightmare};
const auto dcb = encode_create_match_req(dcreq);
const auto dcd = decode_create_match_req(dcb.data(), dcb.size());
REQUIRE(dcd.has_value());
REQUIRE(dcd->difficulty == Difficulty::Nightmare);

MatchSummary dsum{1003, GameMode::Survival, "war_sunset_arena", 3, 4, false, Difficulty::Hard};
MatchListMsg dlist;
dlist.matches.push_back(dsum);
const auto dlb = encode_match_list(dlist);
const auto dld = decode_match_list(dlb.data(), dlb.size());
REQUIRE(dld.has_value());
REQUIRE(dld->matches[0].difficulty == Difficulty::Hard);

LobbyStateMsg lobby;
lobby.match_id = 5;
lobby.difficulty = Difficulty::Easy;
const auto lob = encode_lobby_state(lobby);
const auto lod = decode_lobby_state(lob.data(), lob.size());
REQUIRE(lod.has_value());
REQUIRE(lod->difficulty == Difficulty::Easy);

REQUIRE(kProtocolVersion == 7);
auto bad = dcb;
bad.back() = 9; // difficulty is the final byte; 9 is out of range
REQUIRE_FALSE(decode_create_match_req(bad.data(), bad.size()).has_value());
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build -j && ctest --test-dir build -R protocol --output-on-failure`
Expected: compile error, `Difficulty` and `difficulty` members do not exist.

- [ ] **Step 3: Implement enum, names, fields, encode/decode**

In `Protocol.hpp`:

```cpp
enum class Difficulty : std::uint8_t { Easy = 0, Normal = 1, Hard = 2, Nightmare = 3 };

constexpr std::string_view difficulty_name(Difficulty difficulty) noexcept {
    switch (difficulty) {
        case Difficulty::Easy: return "Easy";
        case Difficulty::Normal: return "Normal";
        case Difficulty::Hard: return "Hard";
        case Difficulty::Nightmare: return "Nightmare";
    }
    return "Normal";
}
```

Set `kProtocolVersion = 7`. Append `Difficulty difficulty = Difficulty::Normal;` to `MatchSummary`, `CreateMatchReq`, and `LobbyStateMsg`. In `Protocol.cpp`, write the byte last in each encoder and read it last with `read_enum(r, msg.difficulty, Difficulty::Nightmare)` in each decoder (`read_enum` already rejects out-of-range bytes, which makes the bad-byte test return `std::nullopt`).

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build -j && ctest --test-dir build -R protocol --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/common/net/Protocol.hpp src/common/net/Protocol.cpp tests/test_protocol.cpp
git commit -m "feat(net): carry match difficulty in protocol v7"
```

---

### Task 2: Difficulty presets, map threat, and map ordering

**Files:**
- Modify: `src/common/content/ContentTypes.hpp` (`GameplayConfig` ~141, `MapDef` ~89)
- Modify: `src/common/content/ContentRegistry.hpp` / `.cpp` (`load_gameplay_config`, `load_maps`, accessor)
- Modify: `config/gameplay.yaml`, `config/maps/*.yaml`
- Test: `tests/test_content_registry.cpp`

**Interfaces:**
- Consumes: nothing from Task 1 (content layer stays protocol-free).
- Produces:
  - `struct undying::DifficultyPreset` with fields `spawn_count_mult`, `hp_mult`, `speed_mult`, `damage_mult`, `special_cap_mult`, `special_cooldown_mult`, `spawn_cooldown_mult` (all `float`), `std::array<float,3> special_unlock_sec`, `special_intro_progress`, `witch_intro_progress`, `loot_mult` (`float`).
  - `struct undying::ThreatDef { float spawn_mult = 1.0f; float special_cap_mult = 1.0f; float loot_mult = 1.0f; };`
  - `GameplayConfig::difficulties` (`std::array<DifficultyPreset, 4>`), `MapDef::threat` (`ThreatDef`).
  - `const DifficultyPreset& ContentRegistry::difficulty_preset(std::size_t index) const noexcept;` (clamps to 3).

- [ ] **Step 1: Write the failing test**

Add to `tests/test_content_registry.cpp`:

```cpp
SECTION("Difficulty presets and map threat load from YAML") {
    const auto& normal = reg_a.difficulty_preset(1);
    REQUIRE(normal.spawn_count_mult == Catch::Approx(1.0f));
    REQUIRE(normal.hp_mult == Catch::Approx(1.0f));
    REQUIRE(normal.special_unlock_sec[0] == Catch::Approx(20.0f));

    const auto& nightmare = reg_a.difficulty_preset(3);
    REQUIRE(nightmare.spawn_count_mult == Catch::Approx(1.55f));
    REQUIRE(nightmare.hp_mult == Catch::Approx(1.55f));
    REQUIRE(nightmare.special_unlock_sec[0] == Catch::Approx(0.0f));
    REQUIRE(nightmare.witch_intro_progress == Catch::Approx(0.0f));
    REQUIRE(nightmare.loot_mult == Catch::Approx(0.60f));

    const GameplayConfig defaults;
    REQUIRE(defaults.difficulties[0].hp_mult == Catch::Approx(1.0f)); // missing block -> Normal values

    REQUIRE(reg_a.find_map("war_street_arena")->threat.spawn_mult == Catch::Approx(1.00f));
    REQUIRE(reg_a.find_map("war_night_arena")->threat.spawn_mult == Catch::Approx(1.10f));
    REQUIRE(reg_a.find_map("war_industrial_arena")->threat.spawn_mult == Catch::Approx(1.25f));
    REQUIRE(reg_a.find_map("war_sunset_arena")->threat.spawn_mult == Catch::Approx(1.40f));
    REQUIRE(reg_a.find_map("war_sunset_arena")->threat.loot_mult == Catch::Approx(0.75f));

    REQUIRE(reg_a.maps()[0].id == "war_street_arena");
    REQUIRE(reg_a.maps()[1].id == "war_night_arena");
    REQUIRE(reg_a.maps()[2].id == "war_industrial_arena");
    REQUIRE(reg_a.maps()[3].id == "war_sunset_arena");
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build -j && ctest --test-dir build -R content --output-on-failure`
Expected: compile error, missing types/accessor.

- [ ] **Step 3: Implement types, parsing, sorting**

Add `#include <array>` to `ContentTypes.hpp`, the two structs, the two fields. Default-construct every `DifficultyPreset` with the **Normal** values from the spec so a missing block behaves like Normal.

In `ContentRegistry.cpp`, parse `root["difficulty"]` with keys `easy|normal|hard|nightmare`; read each field with `read_or`; read `special_unlock_sec` as a 3-element sequence falling back to the Normal array. Parse `root["threat"]` in `load_maps`. Change the map sort to:

```cpp
std::sort(maps_.begin(), maps_.end(), [](const auto& a, const auto& b) {
    if (a.threat.spawn_mult != b.threat.spawn_mult) return a.threat.spawn_mult < b.threat.spawn_mult;
    return a.id < b.id;
});
```

Write the YAML blocks exactly as in the spec's preset table, and add each map's `threat:` block with the values in the spec's map table.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build -j && ctest --test-dir build -R content --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/common/content config/gameplay.yaml config/maps tests/test_content_registry.cpp
git commit -m "feat(content): add difficulty presets, map threat, difficulty-ordered maps"
```

---

### Task 3: Chokepoints and walkable-gap validation

**Files:**
- Modify: `src/common/content/ContentRegistry.hpp` / `.cpp` (free function + `validate_references`)
- Modify: `src/common/world/CampaignGenerator.cpp` (chokepoint chunk mix)
- Modify: `config/maps/war_street_arena.yaml`, `war_night_arena.yaml`, `war_industrial_arena.yaml`, `war_sunset_arena.yaml`
- Test: `tests/test_content_registry.cpp`, `tests/test_campaign_and_persistence.cpp`

**Interfaces:**
- Consumes: `MapDef::threat` from Task 2.
- Produces: `float undying::largest_walkable_gap(float width, float road_y_min, float road_y_max, const std::vector<ObstaclePlacement>& obstacles) noexcept;`

- [ ] **Step 1: Write the failing test**

Add to `tests/test_content_registry.cpp`:

```cpp
SECTION("Every map and chunk leaves a walkable corridor and maps carry chokepoints") {
    for (const auto& m : reg_a.maps()) {
        REQUIRE(largest_walkable_gap(m.width, m.road_y_min, m.road_y_max, m.obstacles) >= 50.0f);
    }
    for (const auto& c : reg_a.chunks()) {
        REQUIRE(largest_walkable_gap(c.width, c.road_y_min, c.road_y_max, c.obstacles) >= 50.0f);
    }
    REQUIRE(reg_a.find_map("war_street_arena")->obstacles.size() == 7);
    REQUIRE(reg_a.find_map("war_night_arena")->obstacles.size() == 10);
    REQUIRE(reg_a.find_map("war_industrial_arena")->obstacles.size() == 11);
    REQUIRE(reg_a.find_map("war_sunset_arena")->obstacles.size() == 13);
}
```

Add to `tests/test_campaign_and_persistence.cpp`:

```cpp
SECTION("Campaign chokepoint count follows map threat") {
    const auto count_chokepoints = [&](const char* map_id) {
        const MapDef* base = registry.find_map(map_id);
        REQUIRE(base != nullptr);
        const auto gen = CampaignGenerator::generate(registry, *base, 4242, 5);
        return std::count_if(gen.spans.begin(), gen.spans.end(),
                             [](const auto& s) { return s.role == "chokepoint"; });
    };
    REQUIRE(count_chokepoints("war_street_arena") == 0);
    REQUIRE(count_chokepoints("war_night_arena") == 1);
    REQUIRE(count_chokepoints("war_industrial_arena") == 1);
    REQUIRE(count_chokepoints("war_sunset_arena") == 2);
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build -j && ctest --test-dir build -R "content|campaign" --output-on-failure`
Expected: compile error, `largest_walkable_gap` missing (or gap/count assertion failure).

- [ ] **Step 3: Implement validation, author chokepoints, weight campaign chunks**

Implement `largest_walkable_gap` by sampling `x` from `0` to `width` in `10.0f` steps, collecting `[y-half_d, y+half_d]` for obstacles whose `[x-half_w, x+half_w]` contains the sample, clamping to the road band, merging intervals, and returning the largest uncovered span including both curbs. Call it in `validate_references` for every map and chunk and throw `std::runtime_error("Map/chunk '<id>' blocks the road")` when the result is `< 50.0f`.

Author the chokepoints (append to each map's `obstacles:`):

- Ruined Boulevard, 1 pair at `x = 3400`: `crater1`, `half_w 88`, `half_d 20`, `y 925` and `y 1035`, `blocks_bullets: false`.
- Moonlit Ruins, 2 pairs at `x = 3500` and `x = 4600`: `wheels_stack`, `half_w 62`, `half_d 22`, `y 927` and `y 1033`, `blocks_bullets: true`.
- Ashen Industrial, 3 pairs at `x = 2500`, `3600`, `4700`: `cracks1`, `half_w 112`, `half_d 24`, `y 929` and `y 1031`, `blocks_bullets: false`.
- Sunset Plaza, 4 pairs at `x = 1400`, `2500`, `3500`, `4400`: `bricks1`, `half_w 76`, `half_d 24`, `y 929` and `y 1031`, `blocks_bullets: true`.

Each pair leaves a 54–70 unit central gap. In `CampaignGenerator::generate`, replace the uniform `middle_pool` pick with a deterministic split: `target = clamp(lround(mid_n * (base_theme_map.threat.spawn_mult - 1.0f)), 0, mid_n)` entries are drawn from `chokepoint` chunks and `mid_n - target` from `street` chunks (falling back to any middle chunk when a pool is empty), then the list is shuffled with the existing `rng`. This yields exactly `target` chokepoint spans for the test (0 / 1 / 1 / 2).

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build -j && ctest --test-dir build -R "content|campaign" --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/common/content src/common/world config/maps tests/test_content_registry.cpp tests/test_campaign_and_persistence.cpp
git commit -m "feat(maps): add threat-scaled chokepoints with walkable-gap validation"
```

---

### Task 4: Preset-driven AI Director

**Files:**
- Modify: `src/server/AIDirector.hpp` / `.cpp`
- Test: `tests/test_combat_and_director.cpp`

**Interfaces:**
- Consumes: `DifficultyPreset`, `ThreatDef` (Task 2), `net::Difficulty` (Task 1).
- Produces:
  - `AIDirector(net::GameMode mode, std::uint32_t seed, const ContentRegistry& registry, net::Difficulty difficulty = net::Difficulty::Normal, ThreatDef threat = {})`
  - `int AIDirector::max_commons_for(int players) const noexcept;`
  - `int AIDirector::max_specials_for(int players) const noexcept;`

- [ ] **Step 1: Write the failing test**

Add to `tests/test_combat_and_director.cpp`:

```cpp
TEST_CASE("Difficulty drives director caps and special unlock timing", "[server][director][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    const AIDirector normal(GameMode::Survival, 7, registry, Difficulty::Normal, ThreatDef{});
    REQUIRE(normal.max_commons_for(1) == 11);  // 6 + 3 + 2 survival wave term
    REQUIRE(normal.max_commons_for(4) == 20);  // 6 + 12 + 2
    REQUIRE(normal.max_specials_for(4) == 5);

    ThreatDef sunset;
    sunset.spawn_mult = 1.40f;
    sunset.special_cap_mult = 1.15f;
    const AIDirector nightmare(GameMode::Survival, 7, registry, Difficulty::Nightmare, sunset);
    REQUIRE(nightmare.max_commons_for(4) == 43); // (6 + 12 + 2 wave) * 1.55 * 1.40
    REQUIRE(nightmare.max_specials_for(4) == 8); // 9.2 clamped to 8

    SECTION("Nightmare spawns a special during the first build-up; Easy does not") {
        auto run = [&](net::Difficulty difficulty) {
            AIDirector director(GameMode::Survival, 7, registry, difficulty, ThreatDef{});
            DirectorTelemetry tel{};
            tel.player_count = 2;
            bool saw_special = false;
            for (int s = 0; s < 13; ++s) {
                tel.elapsed_sec = static_cast<float>(s);
                for (const auto& req : director.update(1.0f, tel)) {
                    const auto* edef = registry.find_enemy(req.enemy_id);
                    if (edef && edef->is_special) saw_special = true;
                }
            }
            return saw_special;
        };
        REQUIRE(run(Difficulty::Nightmare));
        REQUIRE_FALSE(run(Difficulty::Easy));
    }
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build -j && ctest --test-dir build -R director --output-on-failure`
Expected: compile error, constructor arity and cap methods missing.

- [ ] **Step 3: Implement preset-driven director**

Store `DifficultyPreset preset_` and `ThreatDef threat_` copies. Implement:

```cpp
int max_commons_for(int players) const noexcept;   // round((6 + 3*p + survival_wave_term) * preset_.spawn_count_mult * threat_.spawn_mult)
int max_specials_for(int players) const noexcept;  // clamp(round((1+p) * preset_.special_cap_mult * threat_.special_cap_mult), 1, 8)
```

Use those in `update`. Burst = `round((4 + 2*p) * spawn_count_mult * threat_.spawn_mult)`. Cooldowns = base × `spawn_cooldown_mult` / `special_cooldown_mult`. `max_unlocked_special_cost` becomes pure time: `< unlock[0]` → 0, `< unlock[1]` → 4, `< unlock[2]` → 5, else 100. Remove all `wave_number_` conditions from unlock and Witch guarantee; Witch spawns once `elapsed_sec >= preset_.special_unlock_sec[2]`. Scale `trigger_witch_horde` count by `spawn_count_mult * threat_.spawn_mult`.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build -j && ctest --test-dir build -R director --output-on-failure`
Expected: PASS (existing director tests still pass).

- [ ] **Step 5: Commit**

```bash
git add src/server/AIDirector.hpp src/server/AIDirector.cpp tests/test_combat_and_director.cpp
git commit -m "feat(server): preset-driven director pressure and special unlocks"
```

---

### Task 5: MatchRoom spawn strength, roster, and player scaling

**Files:**
- Modify: `src/server/MatchRoom.hpp` (ctor, accessor, helpers)
- Modify: `src/server/MatchRoom.cpp` (`spawn_enemy_at`, `collect_telemetry`, `spawn_initial_entities`, `start_match`)
- Test: `tests/test_combat_and_director.cpp`

**Interfaces:**
- Consumes: `DifficultyPreset`/`ThreatDef` accessors (Task 2), `Difficulty` (Task 1), `AIDirector` ctor (Task 4).
- Produces:
  - `MatchRoom(..., const ContentRegistry& registry, net::Difficulty difficulty = net::Difficulty::Normal)`
  - `net::Difficulty MatchRoom::difficulty() const noexcept`
  - `float MatchRoom::player_hp_mult() const noexcept` (private; `1 + 0.15*(living-1)`, min 1 living)

- [ ] **Step 1: Write the failing test**

Add to `tests/test_combat_and_director.cpp`:

```cpp
TEST_CASE("Difficulty and player count scale zombie health, roster, and opening specials", "[server][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_street_arena");
    REQUIRE(map != nullptr);

    auto spawn_hp = [&](net::Difficulty difficulty, int players) {
        MatchRoom room(5000 + players, GameMode::ClearTheZone, *map, 9, registry, difficulty);
        std::string err;
        for (int i = 0; i < players; ++i) {
            REQUIRE(room.add_player(static_cast<std::uint32_t>(i + 1), "P", "idf", err));
        }
        REQUIRE(room.start_match(err));
        room.clear_enemies_for_test();
        room.spawn_enemy_at("zombie", {2500.0f, 950.0f, 0.0f}, false, false);
        const auto snap = room.build_snapshot_for(1);
        for (const auto& e : snap.entities) {
            if (e.kind == NetEntityKind::Enemy) return e.max_health;
        }
        return 0.0f;
    };

    REQUIRE(spawn_hp(Difficulty::Normal, 1) == Catch::Approx(55.0f));
    REQUIRE(spawn_hp(Difficulty::Normal, 4) == Catch::Approx(55.0f * 1.45f));
    REQUIRE(spawn_hp(Difficulty::Nightmare, 1) == Catch::Approx(55.0f * 1.55f));

    MatchRoom room(5100, GameMode::ClearTheZone, *map, 10, registry, Difficulty::Nightmare);
    std::string err;
    REQUIRE(room.add_player(1, "P", "idf", err));
    REQUIRE(room.start_match(err));
    REQUIRE(room.build_lobby_state().difficulty == Difficulty::Nightmare);
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build -j && ctest --test-dir build -R difficulty --output-on-failure`
Expected: compile error, constructor/accessor missing.

- [ ] **Step 3: Implement scaling and roster changes**

Ctor copies `difficulty_`, `preset_ = registry.difficulty_preset(index)`, `threat_ = map.threat`. `start_match` passes both to `AIDirector`. `spawn_enemy_at` multiplies `max_health` by `preset_.hp_mult * player_hp_mult()`, `speed_mult` by `preset_.speed_mult`, `damage_mult` by `preset_.damage_mult` (keep the existing `extra` multipliers as factors).

`collect_telemetry` counts only `alive` soldiers for `player_count`, min 1.

In `spawn_initial_entities`:

```cpp
const float count_scale = preset_.spawn_count_mult * threat_.spawn_mult;
const int total_enemies = std::min<int>(80, std::lround((((mode_ == GameMode::Campaign) ? 34 : 30)
                                                         + 6 * players) * count_scale));
const float intro = preset_.special_intro_progress;
const float tier2 = intro + 0.25f * (1.0f - intro);
const float tier3 = intro + 0.50f * (1.0f - intro);
const float witch_at = preset_.witch_intro_progress;
```

Gate special choice by `progress >= tier2` / `progress >= tier3` instead of `0.50f` / `0.72f`, place the guaranteed Witch at `progress >= witch_at`, and scale Survival's starting commons to `lround((5 + 2 * players) * count_scale)`.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build -j && ctest --test-dir build -R difficulty --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/server/MatchRoom.hpp src/server/MatchRoom.cpp tests/test_combat_and_director.cpp
git commit -m "feat(server): difficulty and living-player scaling for zombie strength and rosters"
```

---

### Task 6: Loot scarcity

**Files:**
- Modify: `src/server/MatchRoom.cpp` (initial pickups in `spawn_initial_entities`, `spawn_survival_supply_drop`)
- Test: `tests/test_bots_pause_pickups.cpp`

**Interfaces:**
- Consumes: `preset_.loot_mult`, `threat_.loot_mult` (Tasks 2/5).
- Produces: no public API.

- [ ] **Step 1: Write the failing test**

Add to `tests/test_bots_pause_pickups.cpp`:

```cpp
TEST_CASE("Loot scales with difficulty and map while keeping an ammo crate", "[server][pickups][difficulty]") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));

    auto pickup_kinds = [&](const char* map_id, net::Difficulty difficulty, std::uint32_t seed) {
        const MapDef* map = registry.find_map(map_id);
        REQUIRE(map != nullptr);
        MatchRoom room(6000, GameMode::ClearTheZone, *map, seed, registry, difficulty);
        std::string err;
        REQUIRE(room.add_player(1, "Solo", "idf", err));
        REQUIRE(room.start_match(err));
        for (int i = 0; i < 1000; ++i) room.tick(0.1f); // well past the last stagger
        std::vector<NetPickupKind> kinds;
        for (const auto& p : room.build_snapshot_for(1).pickups) kinds.push_back(p.kind);
        return kinds;
    };

    const auto easy = pickup_kinds("war_street_arena", Difficulty::Easy, 1);
    const auto nightmare = pickup_kinds("war_sunset_arena", Difficulty::Nightmare, 1);
    REQUIRE(easy.size() == 5);
    REQUIRE(nightmare.size() == 2);
    REQUIRE(std::count(nightmare.begin(), nightmare.end(), NetPickupKind::AmmoCrate) >= 1);

    REQUIRE(pickup_kinds("war_sunset_arena", Difficulty::Nightmare, 1) ==
            pickup_kinds("war_sunset_arena", Difficulty::Nightmare, 1));
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build -j && ctest --test-dir build -R pickups --output-on-failure`
Expected: FAIL, nightmare size is 5.

- [ ] **Step 3: Implement scaling**

Before sorting `initial_pickups`, sort by `x`, then keep `max(1, lround(n * loot_mult))` evenly spaced entries (`loot_mult = preset_.loot_mult * threat_.loot_mult`, clamped to `[0,1]`). If the original list contained an `AmmoCrate` and the kept list does not, swap the kept item nearest an original ammo crate for that crate. Do the same Medkit guarantee for Campaign. Handle `n <= 1` by keeping the whole list.

In `spawn_survival_supply_drop`, always spawn the Ammo Crate and the Medkit/Pills, and spawn the Grenade Pack only when `loot_mult >= 0.6f`.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build -j && ctest --test-dir build -R pickups --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/server/MatchRoom.cpp tests/test_bots_pause_pickups.cpp
git commit -m "feat(server): scale loot scarcity by difficulty and map threat"
```

---

### Task 7: Server/client wiring and UI

**Files:**
- Modify: `src/server/GameServer.cpp` (CreateMatchReq handler)
- Modify: `src/server/MatchRoom.cpp` (`build_lobby_state`, `build_summary`)
- Modify: `src/client/net/NetworkClient.hpp` / `.cpp` (`create_match`)
- Modify: `src/client/main.cpp` (create-match UI ~520, lobby header, match browser rows)
- Test: `tests/test_protocol.cpp`

**Interfaces:**
- Consumes: all previous tasks.
- Produces: `NetworkClient::create_match(net::GameMode mode, std::string_view map_id, std::uint32_t seed, std::string_view soldier_id, net::Difficulty difficulty = net::Difficulty::Normal)`.

- [ ] **Step 1: Write the failing test**

Add to `tests/test_protocol.cpp`:

```cpp
SECTION("Lobby and summary expose the match difficulty") {
    ContentRegistry registry;
    REQUIRE_NOTHROW(registry.load_from_directory(UNDYING_TEST_CONFIG_DIR));
    const MapDef* map = registry.find_map("war_night_arena");
    REQUIRE(map != nullptr);

    MatchRoom room(3001, GameMode::Survival, *map, 5, registry, Difficulty::Hard);
    std::string err;
    REQUIRE(room.add_player(1, "Host", "idf", err));
    REQUIRE(room.build_lobby_state().difficulty == Difficulty::Hard);
    REQUIRE(room.build_summary().difficulty == Difficulty::Hard);
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cmake --build build -j && ctest --test-dir build -R protocol --output-on-failure`
Expected: FAIL, lobby/summary difficulty is Normal.

- [ ] **Step 3: Implement wiring and UI**

`GameServer` passes `req->difficulty` into `MatchRoom`. `build_lobby_state` and `build_summary` set `difficulty_`. `NetworkClient::create_match` takes and encodes it. In `main.cpp`: pass `static_cast<net::Difficulty>(app.create_difficulty_idx)`, delete the `"(not implemented yet)"` label, and render `net::difficulty_name(lobby.difficulty)` in the lobby header and each match-browser row.

- [ ] **Step 4: Run test to verify it passes**

Run: `cmake --build build -j && ctest --test-dir build -R protocol --output-on-failure`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add src/server src/client tests/test_protocol.cpp
git commit -m "feat(ui): send and display match difficulty end to end"
```

---

### Task 8: Full verification and balance smoke

**Files:**
- No code changes expected; fix regressions only.

- [ ] **Step 1: Run the full suite**

Run: `cmake --build build -j && ctest --test-dir build --output-on-failure`
Expected: all tests pass, including the pre-existing director, combat, campaign, pickup, and protocol suites.

- [ ] **Step 2: Verify baseline numbers**

Run the new difficulty tests with verbose output and confirm Normal 1p Ruined Boulevard is within ±10% of the pre-change values (roster 36, survival opening commons 7, `max_commons_for(1) == 11`).

- [ ] **Step 3: Smoke-test the server headless**

Start `build/undying_server` (or the repo's documented server command), create a 4-player Nightmare Sunset Plaza match with bots through the client or cheat path, and confirm it ticks without stalls while the roster spawns. If the tick budget suffers, lower the initial-roster cap from 80 and note it in the spec.

- [ ] **Step 4: Commit any fixes**

```bash
git add -A
git commit -m "test(difficulty): verify full difficulty pipeline and baseline parity"
```
