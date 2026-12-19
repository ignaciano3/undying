# Undying — Agent Guide

A 2.5D cooperative zombie survival shooter built in **ISO C++23** with **SDL3**, **SDL3_mixer**, **SDL3_ttf**, **Dear ImGui**, **ENet**, **yaml-cpp**, and **Catch2**. All third-party dependencies are vendored as git submodules under `vendor/`.

## Repository Map

- `src/common/` (`undying_common` / `Undying::Common`) — headless shared library: 2.5D math/projection, `StatBlock`, YAML `ContentRegistry`, binary ENet `Protocol`, `CampaignGenerator`, `MapSpatial`. See [src/common/AGENTS.md](src/common/AGENTS.md).
- `src/server/` (`undying_server_lib` / `Undying::ServerLib`, `undying_server`) — headless authoritative server: `GameServer`, `MatchRoom`, `AIDirector`, `MatchSpawner`, `LeaderboardStore`, and decoupled `ai/` controllers/navigation. See [src/server/AGENTS.md](src/server/AGENTS.md).
- `src/client/` (`undying_client`) — SDL3 callback app (`main.cpp`), `NetworkClient`, `MultiplayerScene`, endgame cinematics, `Renderer25D`/`Camera25D`/`SpriteSheet`, ImGui `ui/`, `AudioManager`, and `SandboxScene`. See [src/client/AGENTS.md](src/client/AGENTS.md).
- `tests/` (`undying_tests`) — 57 Catch2 tests covering common, server, AI, protocol, campaign, persistence, and pure-logic client modules (`DefeatCinematic`, `ExtractionCinematic`, `ZoneClearCinematic`, `Camera25D`).
- `config/` — data-driven YAML manifests: `soldiers/`, `weapons/`, `enemies/`, `projectiles/`, `maps/`, `chunks/`, plus `gameplay.yaml`, `server.yaml`, `client.yaml`, `audio.yaml`.
- `media/` — visual/audio assets: `backgrounds/War1..War4` (`Bright`/`Pale`), `characters/<Name>/*.png`, `pickups/`, `projectiles/`, `hazards/`, `props/`, `music/`, `sfx/`, `ui/`.
- `docs/` — [GAME_REQUIREMENTS.md](docs/GAME_REQUIREMENTS.md) (full GRD; read only relevant sections when checking design specs) and `docs/superpowers/` (feature specs/plans).
- `vendor/` — vendored third-party git submodules (**do not edit**).
- `data/` — runtime leaderboard persistence (`survival_leaderboard.yaml`, gitignored).

## Build, Test & Run

```bash
# Configure & build all targets (common, server, client, tests)
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j

# Run full Catch2 suite (or filter with -R "<regex>")
ctest --test-dir build --output-on-failure

# Run locally (undying_stage_runtime_files copies config/ and media/ next to binaries on every build)
./build/src/server/undying_server   # UDP port 7777 default (config/server.yaml)
./build/src/client/undying_client   # 1920x1080 default (config/client.yaml)

# Local Release package into dist/
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j
ctest --test-dir build-release --output-on-failure
cpack --config build-release/CPackConfig.cmake -B dist
```

CI/release workflow lives at `.github/workflows/release.yml` (triggers on `v*` tags or manual dispatch).

## Core Architectural Invariants

1. **2.5D Coordinate Space** (`src/common/math/Vec3.hpp`, `src/common/math/Projection25D.hpp`):
   - `x` = horizontal street, `y` = walkable road depth (`road_y_min..road_y_max`), `z` = height above ground (`0` = road).
   - Virtual viewport is `1920x1080`; projection is `(x - camera_x, y - z - camera_y)`.
   - Ground `FootprintBox` drives depth alignment (`aligned_in_depth`), headshots (`aligned_for_headshot`), elevation overlap (`overlaps_elevation`), solid collision (`collides_with`), and elliptical AoE (`within_elliptical_aoe`).
   - Circular arenas wrap X via `wrap_x`, `wrapped_delta_x`, and `map_delta_x`.
2. **Authoritative Server & Protocol** (`src/common/net/Protocol.hpp`):
   - Server ticks at 60 Hz and broadcasts snapshots at 25 Hz (`config/server.yaml`).
   - `kChannelReliable` (`0`) carries lobby/control/events/results; `kChannelUnreliable` (`1`) carries inputs and world snapshots.
   - Handshake validates both `kProtocolVersion` (currently `8`) and `ContentRegistry::manifest_hash()`.
   - Bot player IDs start at `kBotPlayerIdBase` (`0x40000000u`).
3. **Data-Driven Content** (`src/common/content/ContentRegistry.hpp`):
   - YAML manifests load deterministically (sorted by ID/threat), validate cross-references and road walkability (`largest_walkable_gap >= 50.0f`), and compute a 64-bit FNV-1a `manifest_hash()`.
   - Required projectile configs: `frag_grenade`, `smoke_grenade`, `airstrike_bomb`, `venom_ball`.
4. **Game Modes & Difficulty**:
   - `ClearTheZone`, `Survival` (tiled horizontally via `repeat_map_horizontally` using `survival_map_repeats`), and `Campaign` (seeded procedural stitching via `CampaignGenerator`: `safe_room_start` -> middle chunks -> `extraction_finale`).
   - Four difficulties (`Easy`, `Normal`, `Hard`, `Nightmare`) tuned in `config/gameplay.yaml`.
5. **Extensibility Hooks**:
   - `StatBlock` evaluates `(base + sum(flat)) * product(multipliers)`.
   - `PlayerLoadout` reserves future skill-tree IDs; `EnemyDef::params` holds per-behavior tuning knobs; `MatchRoom` accepts injectable `ISoldierController` and `IEnemyController` policies.

## Coding Conventions

- ISO C++23 with `CMAKE_CXX_EXTENSIONS OFF`.
- Strict warnings via `undying_warnings`: `-Wall -Wextra -Wpedantic` (MSVC `/W4 /permissive-`).
- Namespaces: `undying`, `undying::net`, `undying::server`, `undying::server::ai`, `undying::client`, `undying::client::ui`.
- Keep `src/common/` and `src/server/` completely free of SDL dependencies, and keep pure logic/math client modules decoupled from SDL rendering so `undying_tests` can compile and test them directly.

## Where to Look Next

- Subsystem guides: [src/common/AGENTS.md](src/common/AGENTS.md), [src/server/AGENTS.md](src/server/AGENTS.md), [src/client/AGENTS.md](src/client/AGENTS.md).
- Repeatable workflows (`.agents/skills/`): `add-game-content`, `extend-protocol`, `build-and-test`.
- Design specs in [docs/GAME_REQUIREMENTS.md](docs/GAME_REQUIREMENTS.md): §2 Architecture, §3 2.5D Pipeline, §4 Soldiers, §5 Infected, §6 Weapons/Loot, §7 Hitboxes/Collision, §8 AI Director, §9 Game Modes/Camera, §10 Controls/UI/Audio, §11 Extensibility, §12 Config/Cheats/Tests, §13 Assets.

## Keeping Docs Current

Update this file (and the relevant subsystem `AGENTS.md` or skill) when changing CMake targets, directory layout, `kProtocolVersion`, content categories, or build/test commands.
