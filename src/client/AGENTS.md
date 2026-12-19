# `src/client/` — SDL3 Game Client (`undying_client`)

Hardware-accelerated 2.5D SDL3 client with Dear ImGui menus/HUD, ENet networking, and SDL3_mixer audio. Links `Undying::Common`, `Undying::ServerLib` (for embedded local hosting via **Play Solo / Host Local Game**), `ENet::ENet`, `SDL3`, `SDL3_mixer`, `SDL3_ttf`, and `ImGui::ImGui`.

## Modules

- `main.cpp` — uses `SDL_MAIN_USE_CALLBACKS` (`SDL_AppInit`, `SDL_AppEvent`, `SDL_AppIterate`, `SDL_AppQuit`). Owns `ClientApp`, optional embedded `undying::server::GameServer`, and `AppScreen` state machine (`MainMenu`, `OfflineSandbox`, `MatchBrowser`, `LobbyRoom`, `InMatch`, `CreateMatch`). Reads `config/client.yaml` relative to `SDL_GetBasePath()` and stores writable user data (`imgui.ini`, local leaderboards) under `SDL_GetPrefPath("Undying", "Undying")`.
- `net/NetworkClient.{hpp,cpp}` — non-blocking ENet client: handshake, match browser, lobby/bot/pause/cheat reliable requests, unreliable `ClientInputMsg`, latest `WorldSnapshotMsg`, `LeaderboardsMsg`, `MatchResultMsg`, and drained `CombatEventMsg` queue.
- `net/MultiplayerScene.{hpp,cpp}` — interpolates snapshots into `VisualEntity`/`VisualProjectile`, triggers VFX/SFX from combat events, samples keyboard/throw-charge inputs, and drives endgame cinematics.
- `net/{DefeatCinematic,ExtractionCinematic,ZoneClearCinematic}.{hpp,cpp}` — pure-logic endgame cinematic controllers (compiled directly into `undying_tests` with no SDL rendering dependency).
- `render/Renderer25D.{hpp,cpp}` — virtual `1920x1080` SDL3 renderer: tiled Bright/Pale parallax cross-fade, ground obstacles, acid puddles, extraction beacons, Z-responsive elliptical contact shadows, Y-sorted painter's algorithm for vertical obstacles/sprites/pickups/projectiles, additive tracers & glows, smoke clouds, ambient ash/ember particles, foreground occluders, health bars, and `F2` footprint debug overlay.
- `render/Camera25D.{hpp,cpp}` — horizontal/vertical follow camera with diminishing-returns trauma shake (also compiled directly into `undying_tests`).
- `render/TextureCache.{hpp,cpp}`, `render/SpriteSheet.{hpp,cpp}`, `render/SceneVisuals.{hpp,cpp}` — texture cache, automatic discovery of horizontal square-frame PNG strips per character directory (`AnimationCache`, `SpriteAnimationSet`, `AnimationPlayer`), `SceneVfx`, and obstacle texture resolution.
- `ui/` — Dear ImGui screens & overlays: `MenuScreens.{hpp,cpp}`, `MenuBackdrop.{hpp,cpp}`, `LeaderboardUi.{hpp,cpp}`, `MatchHud.{hpp,cpp}` (HUD, pause menu, match-over summary, `F1` inspector & developer cheats).
- `audio/AudioManager.{hpp,cpp}` — YAML-driven playlists (`menu`, `default`, per-map calm/horde, `extraction_finale`) and SFX pool with `max_simultaneous_sfx` voice limit and per-event cooldown throttling.
- `sandbox/SandboxScene.{hpp,cpp}` — offline local 2.5D sandbox for testing rendering, animations, collisions, weapons, shove, grenades, and airstrikes without a server.

## Invariants

- **Testable pure client units**: keep cinematic logic, camera math, and similar non-rendering helpers free of SDL renderer dependencies so `tests/CMakeLists.txt` can compile and test them directly inside `undying_tests`.
- **Asset paths**: load runtime `config/` and `media/` relative to `SDL_GetBasePath()`, which CMake keeps synced via `undying_stage_runtime_files`.
- **Animation clip naming**: `net_anim_clip()` in `src/common/net/Protocol.hpp` maps `NetAnimState` to PNG strip stems (`Idle`, `Walk`, `Run`, `Shot_1`, `Recharge`, `Attack`, `Grenade`, `Jump`, `Hurt`, `Dead`, `Protect`, `Eating`, `Attack_2`).
