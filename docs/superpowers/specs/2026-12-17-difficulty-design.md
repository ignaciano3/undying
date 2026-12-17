# Difficulty System — Design

> Status: draft for approval · Date: 2026-12-17

## Intent

Difficulty is currently a cosmetic ImGui combo (`src/client/main.cpp:520`) marked
"not implemented yet". Make it real, driven by three inputs:

1. **Player count** (already in `DirectorTelemetry`, but only spawn *count* scales today —
   4-player matches feel too easy because zombie HP never rises).
2. **Difficulty chosen at match creation** (`Easy / Normal / Hard / Nightmare`).
3. **Map chosen** (per-map threat and chokepoints).

And three outputs:

1. **Amount** of zombies.
2. **Health / strength** of each zombie.
3. **What appears, and when** (special infected unlock schedule).

## Goals

- One data-driven preset table, no balance numbers in C++.
- Difficulty fixed at match creation, visible in lobby and match browser.
- 4 players is harder than 1 player in HP as well as count.
- Nightmare = swarm + all special types from second zero.
- Maps have a designer-visible difficulty order, implemented as YAML data.
- Harder maps have more chokepoints and less loot, without ever blocking the road.

## Non-goals

- Final boss (future; the preset/map schema leaves a hook).
- Skill tree, matchmaking, mid-match difficulty changes.
- Changing soldier stats, down/revive rules, or friendly fire.
- Difficulty affecting map geometry procedurally at runtime (chokepoints are authored YAML).

## Anti-goals

- Bullet-sponge commons on Easy/Normal.
- A chokepoint configuration that closes the road (enforced by validation + test).
- Per-map C++ branches; maps differ only by data.
- `if (difficulty == Nightmare)` sprinkled through gameplay code.

## Decisions

### Difficulty enum and wire

- New `enum class Difficulty : std::uint8_t { Easy, Normal, Hard, Nightmare }` in
  `src/common/net/Protocol.hpp`, default `Normal`.
- `CreateMatchReq` gains `difficulty`; `LobbyStateMsg` and `MatchSummary` carry it so the
  lobby/browser can display it.
- `kProtocolVersion` bumped 6 → 7. Unknown/out-of-range values decode to `Normal`.
- Match stores difficulty for its lifetime; it is not content, so it does not enter the
  manifest hash.

### Presets live in `config/gameplay.yaml`

```yaml
difficulty:
  easy:
    spawn_count_mult: 0.70
    hp_mult: 0.90
    speed_mult: 0.90
    damage_mult: 0.85
    special_cap_mult: 0.50
    special_cooldown_mult: 1.60
    special_unlock_sec: [40, 80, 130]   # tier1 / tier2 / tier3
    special_intro_progress: 0.45       # initial-roster modes
    witch_intro_progress: 0.90         # initial-roster modes
    loot_mult: 1.25
  normal:
    spawn_count_mult: 1.00
    hp_mult: 1.00
    speed_mult: 1.00
    damage_mult: 1.00
    special_cap_mult: 1.00
    special_cooldown_mult: 1.00
    special_unlock_sec: [20, 38, 55]
    special_intro_progress: 0.28
    witch_intro_progress: 0.80
    loot_mult: 1.00
  hard:
    spawn_count_mult: 1.30
    hp_mult: 1.25
    speed_mult: 1.08
    damage_mult: 1.10
    special_cap_mult: 1.30
    special_cooldown_mult: 0.75
    special_unlock_sec: [8, 20, 32]
    special_intro_progress: 0.12
    witch_intro_progress: 0.50
    loot_mult: 0.80
  nightmare:
    spawn_count_mult: 1.55
    hp_mult: 1.55
    speed_mult: 1.15
    damage_mult: 1.20
    special_cap_mult: 1.60
    special_cooldown_mult: 0.55
    special_unlock_sec: [0, 0, 0]
    special_intro_progress: 0.00
    witch_intro_progress: 0.00
    loot_mult: 0.60
```

Parsed into `GameplayConfig::difficulties[4]` (`DifficultyPreset` struct). Missing file or
keys fall back to the `normal` values above, so old configs still boot.

### Player-count scaling

Applied per spawn; already-spawned zombies keep their HP (no retroactive changes when a
player joins/leaves mid-match).

```
player_hp_mult     = 1 + 0.15 * (players - 1)     # 1p 1.00 → 4p 1.45
effective_hp       = enemy.max_health * difficulty.hp_mult * player_hp_mult * mode_mult
effective_speed    = difficulty.speed_mult * mode_mult_speed
effective_damage   = difficulty.damage_mult * mode_mult_damage
```

`players` = **living** soldiers, including bots. `collect_telemetry` changes from
counting all soldiers to counting only alive ones (clamped to min 1); downed or pinned
soldiers still count as alive. This keeps difficulty stable when a squadmate dies and
matches the "player count" the director already uses for stress.
`mode_mult` is the existing Survival escalation only; difficulty is not baked into
`SpawnRequest` multipliers — `MatchRoom::spawn_enemy_at` owns the combined value so all
spawn paths (initial roster, director, Witch horde, cheats) get it exactly once.

### Map threat (YAML)

Optional block per map; defaults to 1.0 when absent:

```yaml
threat:
  spawn_mult: 1.10
  special_cap_mult: 1.00
  loot_mult: 0.95
```

`MapDef` gains a `ThreatDef` with these three fields. Map order requested:

| Map | theme | spawn_mult | special_cap_mult | loot_mult |
|---|---|---|---|---|
| Ruined Boulevard | War1 | 1.00 | 1.00 | 1.00 |
| Moonlit Ruins | War4 | 1.10 | 1.00 | 0.95 |
| Ashen Industrial | War2 | 1.25 | 1.10 | 0.85 |
| Sunset Plaza | War3 | 1.40 | 1.15 | 0.75 |

Map threat modulates pressure (count, special cap, loot) but **not** HP or damage; the
difficulty preset owns those. This keeps "same difficulty, different map" readable.
Map order is expressed through these data values: `load_maps` sorts maps by
`threat.spawn_mult` ascending (ties by `id`), so every map-selection list shows
Ruined Boulevard → Moonlit Ruins → Ashen Industrial → Sunset Plaza, and the
no-map fallback picks the easiest map. No separate rank field.

### Director formulas (`AIDirector`)

Replace the hardcoded constants and formulas with preset-driven values:

```
max_commons      = round((6 + 3 * players + survival_wave_term) * count_mult * threat.spawn_mult)
                   survival_wave_term = (mode == Survival) ? 2 * wave_number : 0
peak_burst       = round((4 + 2 * players) * count_mult * threat.spawn_mult)
                   clamped to (0, max_commons - active_commons)
max_specials     = clamp(round((1 + players) * special_cap_mult * threat.special_cap_mult), 1, 8)
spawn_cooldown   = base(1.8 peak / 3.2 build-up) * spawn_cooldown_mult
special_cooldown = base(8 peak / 13 build-up) * special_cooldown_mult
```

Special unlock uses the preset's `special_unlock_sec` tiers instead of the constants
`kTier1..3SpecialUnlockSec`. **Time thresholds fully control tier unlocks; the current
`wave_number_` overrides are removed** so Easy's `[40, 80, 130]` schedule cannot collapse
on a wave transition. Nightmare's zeros unlock everything immediately. The guaranteed
Witch spawns once `elapsed_sec >= special_unlock_sec[2]` (t=0 on Nightmare); the old
"or wave ≥ 2" escape hatch is dropped. Witch horde `trigger_witch_horde` count scales by
the same `count_mult * threat.spawn_mult`.

Add a `spawn_cooldown_mult` to the preset (implicit 1.0 in the table above; Easy could be
1.25, Nightmare 0.75 — builder may tune, keep in YAML). Actually include it explicitly:

| | Easy | Normal | Hard | Nightmare |
|---|---|---|---|---|
| spawn_cooldown_mult | 1.25 | 1.00 | 0.85 | 0.70 |

### Initial roster (Clear the Zone / Campaign)

These modes pre-place their whole roster at match start:

```
total_enemies  = min(80, round((((mode == Campaign) ? 34 : 30) + 6 * players)
                               * count_mult * threat.spawn_mult))
intro          = difficulty.special_intro_progress   # fraction of the street
tier2_progress = intro + 0.25 * (1 - intro)
tier3_progress = intro + 0.50 * (1 - intro)
witch_progress = difficulty.witch_intro_progress
```

`+ 6 * players` applies to both Campaign and Clear the Zone (fixing the current Campaign
roster being flat 34). Special placement: cheapest special at `intro`, second tier at
`tier2_progress`, all tiers at `tier3_progress`; the guaranteed Witch sits at
`witch_progress`. Normal reproduces today's 0.28 / 0.50 / 0.72 / 0.80 closely; Nightmare
puts every tier (Witch included) at progress 0. The 80 cap protects idle-AI cost; verify
with a 4-player Nightmare Sunset smoke run and lower the cap if the tick budget suffers.

Survival's directly pre-spawned commons use the same multipliers:
`round((5 + 2 * players) * count_mult * threat.spawn_mult)` (Normal 1p Boulevard stays 7).

### Loot scarcity

```
loot_mult = difficulty.loot_mult * map.threat.loot_mult
```

Applied uniformly to the initial pickup list (all three modes), campaign chunk loot
anchors, and Survival supply drops:

- Build the candidate list as today, then keep `max(1, round(n * loot_mult))` items,
  chosen evenly by `x` so scarcity is spread across the street.
- If the candidate list contains an Ammo Crate, the kept set always contains at least
  one Ammo Crate (swap it for the nearest kept item). Same guarantee for Medkit in
  Campaign safe rooms.
- Survival supply drop: always spawn the Ammo Crate and the Medkit/Pills; spawn the
  Grenade Pack only when `loot_mult >= 0.6`.

Result: Nightmare + Sunset Plaza = 0.60 × 0.75 = 45% of the pickups; Easy + Boulevard =
125%.

### Chokepoints

No new schema. A chokepoint is an authored pair (or trio) of obstacles in the map's
`obstacles:` list:

- Two blocking props at the same `x`, one hugging the top curb, one the bottom curb,
  leaving a central corridor of 56–70 world units (soldier footprint depth is ~22, so
  this is passable but forces single-file movement).
- `half_d` chosen so each prop covers its curb side; `y` derived from
  `road_y_min/max`, never outside the road band.
- Use only prop kinds present in that map's `theme_dir` (War1: craters; War2: cracks;
  War3: bricks; War4: wheels). `blocks_bullets: true` for vertical props (wheels,
  bricks), `false` for ground props (cracks, craters), matching existing semantics.
- Counts: Ruined Boulevard 1, Moonlit Ruins 2, Ashen Industrial 3, Sunset Plaza 4.
  Spread between `x = 1400` and `width - 800`, minimum 700 apart, avoiding existing
  obstacle footprints and loot anchors.
- Campaign stitches chunks rather than the map's obstacle list; the same count is
  injected by drawing `round(mid_chunks * (spawn_mult - 1))` `chokepoint` chunks in
  `CampaignGenerator` (0/1/1/2 for the default 5 middle chunks).

Enforcement (this is the "don't block the road" guarantee):

- `ContentRegistry::validate_references` (or `load_maps`) samples the map every 10 units
  on `x`, merges blocked `y` intervals inside the road band, and throws if the largest
  free gap is < 50 units. Existing maps already pass; new authored chokepoints cannot
  ship a closed road.
- Same check as an automated test over every map and chunk.

### Client

- Remove `"(not implemented yet)"`.
- Send `create_difficulty_idx` as `Difficulty` in `create_match`.
- Show the difficulty name in the lobby header and in the match-browser row
  (`MatchSummary`).
- Display names come from a small static `difficulty_name()` helper in `Protocol.hpp`,
  shared by client and server; the server remains authoritative for all numbers.

## Files touched (expected)

- `src/common/net/Protocol.hpp/.cpp` — enum, fields, encode/decode, version bump.
- `src/common/content/ContentTypes.hpp` — `DifficultyPreset`, `ThreatDef`,
  `GameplayConfig::difficulties`, `MapDef::threat`.
- `src/common/content/ContentRegistry.cpp` — parse presets/threat, walkable-gap
  validation.
- `src/server/AIDirector.hpp/.cpp` — preset-driven formulas and unlock schedule.
- `src/server/MatchRoom.hpp/.cpp` — store difficulty/threat, central spawn multipliers,
  initial roster, loot scaling, survival drops.
- `src/server/GameServer.cpp` — pass difficulty through create/lobby/match summary.
- `src/client/main.cpp`, `src/client/net/NetworkClient.*` — send and display difficulty.
- `config/gameplay.yaml`, `config/maps/*.yaml` — presets, threat blocks, chokepoints.
- `tests/test_content_registry.cpp`, `test_combat_and_director.cpp`, `test_protocol.cpp`,
  `test_campaign_and_persistence.cpp` — new coverage.

## Tests

1. **Registry**: presets load with expected values; missing `difficulty` block falls back
   to Normal; threat defaults to 1.0.
2. **Walkable-gap**: every map and chunk leaves ≥ 50 units of free road at every sampled
   `x`.
3. **Protocol**: `CreateMatchReq` and `LobbyStateMsg` round-trip difficulty; bad enum
   decodes to Normal.
4. **Director**: Nightmare unlocks all special tiers at t=0; Easy has no specials before
   40 s; `max_commons`/`max_specials` scale with difficulty, map threat, and players;
   determinism with a fixed seed.
5. **Spawn math**: same enemy spawned at 1p vs 4p Nightmare has 1.45× HP; Normal 1p
   matches the pre-change baseline.
6. **Loot**: Nightmare + Sunset yields fewer pickups than Easy + Boulevard and always
   includes at least one Ammo Crate; deterministic per seed.
7. **Regression**: Normal + Ruined Boulevard + 1p stays within ±10% of today's spawn
   cadence; Clear the Zone and Campaign rosters and Survival starting commons within
   ±10% of current counts; Survival wave growth term retained.

## Future boss hook

When bosses arrive, add `boss_id` to the difficulty preset (or map threat block) and a
boss phase to the director. No schema changes needed now beyond keeping these blocks
extensible; this design does not implement any boss behavior.
