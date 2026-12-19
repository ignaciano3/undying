# `src/server/` — Authoritative Server (`undying_server_lib` / `undying_server`)

Headless simulation and ENet host. `undying_server_lib` (`Undying::ServerLib`) depends only on `Undying::Common` and `ENet::ENet`, and is linked by both `undying_server` (`main.cpp`) and `undying_tests`. Never introduce SDL dependencies here.

## Modules

- `GameServer.{hpp,cpp}` — ENet host, `ClientSession` lifecycle, handshake (`protocol_version` + `manifest_hash`), multi-`MatchRoom` routing, fixed-timestep simulation accumulator (`tick_rate_hz`, default 60 Hz) & snapshot broadcast (`snapshot_rate_hz`, default 25 Hz), and `LeaderboardStore` dispatch.
- `MatchRoom.{hpp,cpp}` — authoritative room state: lobby/bots/pause/cheats, movement & obstacle collision, soft separation, combat resolution (gunfire, headshots, piercing, melee shove, frag/smoke grenades, P90 airstrike, downed/bleedout/revive, Jumper pin, Spear frontal guard, Smoke stun, Acid puddles, Witch scream), periodic ammo resupply (scales with living human players only, bots excluded), Campaign extraction holdout, and match-end checks.
- `SimTypes.hpp` — `kGravityZ = 980.0f`, `SimActor`, `ActorAIState`, `SimProjectile`, `SimHazardZone`, `SimPickup`, `PendingPickup`, read-only `SimWorldView` (helpers: `find_actor_by_id`, `find_nearest_soldier`, `active_weapon_for`), `enemy_param()`, and `projectile_def_for()`.
- `AIDirector.{hpp,cpp}` — `BuildUp -> Peak -> Relax` pacing scaled by squad size, `DifficultyPreset`, and `ThreatDef`; manages `common`, `uncommon`, `rare`, and `boss` pools, progressive special unlocks, and `trigger_witch_horde()`.
- `MatchSpawner.{hpp,cpp}` — deterministic `build_initial_spawn_plan()` and `enemy_spawn_y()` (respects road margins).
- `LeaderboardStore.{hpp,cpp}` — atomic YAML persistence (temp file + rename) at `persistence_dir` (default `data/survival_leaderboard.yaml`). Survival ranks all completed runs (longest time = #1); Clear the Zone and Campaign rank victories only (fastest time = #1).
- `ai/Navigation.{hpp,cpp}` — shared spatial/wrapping helpers, `pick_offlane_y`, `compute_initial_flank_offset`, `compute_steering` (obstacle look-ahead + detour hysteresis), and grenade charge/distance solvers.
- `ai/SoldierAI.{hpp,cpp}` — `ISoldierController` -> `SoldierIntent` and default `HeuristicSoldierAI` (co-op formation, downed revive/smoke cover, pin rescue, combat, grenades/airstrikes).
- `ai/EnemyAI.{hpp,cpp}` — `IEnemyController` -> `EnemyIntent` and default `HeuristicEnemyAI` covering all current profiles (`melee_chaser`, `leap_pinner`, `scream_summoner`, `frontal_guard_charger`, `corrosive_spitter`).

## Invariants & Testing Hooks

- **Decoupled AI**: `ISoldierController::decide` and `IEnemyController::decide` read only `SimWorldView` and mutate only `ActorAIState`, returning pure intents (`SoldierIntent` / `EnemyIntent`) that `MatchRoom` executes. Keep simulation logic out of AI classes.
- **Deterministic tests**: `MatchRoom` exposes `set_soldier_controller`, `set_enemy_controller`, `clear_enemies_for_test`, `spawn_enemy_at`, `set_player_position_for_test`, `damage_player_for_test`, `spawn_hazard_zone`, and `spawn_pickup`.
- **String-dispatched profiles**: current `behavior_profile` and `signature_skill_id` checks live in `MatchRoom.cpp`, `ai/EnemyAI.cpp`, and `ai/SoldierAI.cpp`. Keep enemy tuning knobs in YAML `params` and read via `enemy_param()`.
- **Cheats**: server validates `enable_cheats` (`config/server.yaml`); rooms track `cheats_used_`.
