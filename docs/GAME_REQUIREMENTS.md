# Undying — Game Requirements Document (GRD)

> **Version:** 0.2 (Updated with Portability, Extensibility & Future Skill-Tree Hooks)  
> **Genre:** 2.5D Cooperative Top-Down / Belt-Scroller Zombie Survival Shooter  
> **Inspiration:** *Left 4 Dead* & FIUBA *Taller de Programación I (75.42)* specification (`2023.01.trabajo-practico.Left-4-Dead.pdf`)  
> **Tech Stack:** ISO C++23 · CMake · Vendored `vendor/` git submodules (`SDL3`, `SDL3_mixer`, `SDL3_ttf`, `Dear ImGui`, `yaml-cpp`, `ENet`, `Catch2`)

---

## 1. Vision & Scope

**Undying** is a multiplayer 2.5D cooperative action shooter where 1–4 soldiers fight through post-apocalyptic city streets overrun by common and evolved special infected.

Building on the core mechanics of the original university specification, **Undying** modernizes both the technology and gameplay:
- **Modern C++23 & SDL3** with an authoritative headless server and a single-executable SDL3 + Dear ImGui client.
- **True 2.5D depth presentation** using 3D world coordinates `(x, y, z)`, ground-anchor Y-sorting, dynamic contact shadows, subtle perspective scaling, and foreground parallax layers.
- **Left 4 Dead pacing & teamwork**: a server-side **AI Director**, finite primary ammunition with scavenged supply crates, infinite fallback sidearms & melee shoves, deeper special infected counterplay, and seeded chunk-based escape campaigns alongside *Clear the Zone* and *Survival* arenas.
- **Data-driven & extensible design**: soldiers, weapons, enemies, maps, chunks, music playlists, and balance numbers live in external **YAML** manifests backed by modular registries so new content (and a future **skill tree / progression system**) can be added cleanly without rewriting core systems.
- **Zero-setup portability**: all third-party libraries are vendored inside `vendor/` so the repository builds and runs on any machine with only CMake and a C++23 compiler.

---

## 2. System Architecture & Technology Stack

### 2.1 Binaries & Module Layout
The project is structured into three CMake targets:

| Target | Responsibility | Key Dependencies |
|---|---|---|
| `undying_common` | Shared domain math `(x, y, z)`, collision & alignment engine, YAML config models, network message schema & binary serializer, constants/enums. | C++23 STL, `yaml-cpp` |
| `undying_server` | Headless authoritative game server: lobby/match lifecycle, fixed-timestep simulation, AI Director, infected AI, combat resolution, stats & leaderboard persistence. | `undying_common`, `ENet` |
| `undying_client` | Interactive game client: SDL3 2.5D renderer, animation controller, audio mixer, keyboard input, `SDL3_ttf` HUD, Dear ImGui lobby/menus/debug overlay, snapshot interpolation. | `undying_common`, `SDL3`, `SDL3_mixer`, `SDL3_ttf`, `Dear ImGui`, `ENet` |
| `undying_tests` | Automated unit & integration test suite. | `undying_common`, `undying_server`, `Catch2` |

### 2.2 Client-Server Networking Model
- **Authoritative Server**: All physics, movement validation, collision checks, shooting hit detection, damage, AI, loot spawns, and win/loss conditions execute strictly on `undying_server`.
- **Simulation & Snapshot Rates**:
  - Server fixed simulation tick: configurable (default **60 Hz**).
  - Server state snapshot broadcast: configurable (default **20–30 Hz**), containing delta or compact entity snapshots + discrete gameplay events (shots, explosions, screams, hits, revives, phase transitions).
- **Client Responsibilities**:
  - Sends timestamped/sequenced player input commands (movement vector, facing, action flags, grenade charge release).
  - Smoothly interpolates remote entities and reconciles local player motion to prevent jitter.
- **Lobby & Match Lifecycle**:
  - Server accepts concurrent clients and hosts multiple independent matches.
  - A player can **Create Match** (selecting mode, map/theme, optional RNG seed, and soldier class) and receives a unique **Match ID** to share.
  - Other players can **Join Match** by Match ID (or pick from an active lobby list), select their soldier class, and mark Ready.
  - Server scales difficulty dynamically for 1–4 players (with optional AI squadmate backfill deferred as a future toggle if desired).

### 2.3 Portable Self-Contained Build (`vendor/`)
To guarantee the repository builds and runs on **any machine** (Linux, macOS, Windows) without requiring users to pre-install system packages:
- **Vendored Dependencies**: All third-party libraries live under `vendor/` in the repository as pinned **git submodules** (`git clone --recursive`) built directly via CMake `add_subdirectory`:
  - `vendor/SDL` (`SDL3`)
  - `vendor/SDL_mixer` (`SDL3_mixer`)
  - `vendor/SDL_ttf` (`SDL3_ttf`, with vendored FreeType/HarfBuzz)
  - `vendor/imgui` (`Dear ImGui` with SDL3 + SDLRenderer3 backends)
  - `vendor/yaml-cpp` (`yaml-cpp`)
  - `vendor/enet` (`ENet` — reliable/unreliable sequenced UDP)
  - `vendor/Catch2` (`Catch2` v3 test framework)
- **Single-Step Build**: `cmake -B build && cmake --build build` builds all targets directly from `vendor/` (static-linked where possible so executables don't break on missing shared libraries).
- **Working-Directory Independence**: Post-build CMake rules stage `media/` and `config/` alongside the built executables, and runtime asset lookup resolves paths relative to `SDL_GetBasePath()` (client) or an explicit CLI/executable-relative path (server).

### 2.4 Cleanup of Existing Experimental Files
Existing prototype files (`main.cpp`, `GameState.*`, `Character.*`, `rendering/GameRenderer.*`) serve only as early SDL3/SDL3_mixer reference spikes and may be refactored or replaced once the target folder structure (`vendor/`, `src/common`, `src/server`, `src/client`, `tests/`, `config/`, `media/`) is initialized.

---

## 3. 2.5D Coordinate Space, Depth Pipeline & Visual Presentation

To eliminate the "flat 2D wallpaper" feel while staying 100% within SDL3's hardware-accelerated `SDL_Renderer`, **Undying** models the world in **3D coordinates `(x, y, z)`** projected onto a 2.5D belt-scroller view:

- **`X`**: Horizontal position along the street (left/right).
- **`Y`**: Depth across the walkable road band `[road_y_min, road_y_max]`.
- **`Z`**: Vertical elevation above the road (`z = 0` on the ground; `z > 0` for jumping infected, arcing grenades, falling airstrike bombs, bouncing shell casings, and airborne knockback).
- **Screen Projection**:
  - `screenX = (x - camera.x) * scale`
  - `screenY = (y - z) * scale`

### 3.1 Mandatory 2.5D Depth Techniques
1. **Strict Ground-Anchor Y-Sorting (Painter's Algorithm)**
   - Every dynamic entity, obstacle, loot crate, corpse, and projectile is sorted each frame by its **ground foot coordinate (`y`)**, never by sprite top-left. Entities lower on the street naturally occlude those further back.
2. **Projected Ground Contact Shadows**
   - Every character, crate, and airborne object renders a soft, alpha-blended elliptical shadow anchored directly on the ground at `(x, y)` (`z = 0`).
   - As `z` increases (e.g., `Jumper` leap or arcing grenade), the sprite rises by `-z` while the shadow stays pinned to the road and subtly shrinks/fades with height — providing immediate 3D height readability.
3. **Subtle Depth-Based Perspective Scaling & Foreshortening**
   - Sprites scale gently across the walkable road depth (configurable, e.g., `0.88x` at the far back curb `road_y_min` → `1.08x` at the foreground edge `road_y_max`), anchored at bottom-center.
   - Vertical walking speed is foreshortened relative to horizontal speed (configurable ratio, default `vy = 0.65 * vx`) so moving "into" the street matches visual perspective.
4. **Multi-Layer Parallax Including Foreground Occluders**
   - Background layers scroll slower than the camera (`0.05x` sky/sun/moon → `0.2x` distant ruins → `0.45x` buildings → `0.75x` walls/fences → `1.0x` road & gameplay plane).
   - **Foreground parallax layer (`1.15x–1.25x` camera speed)** renders darkened/silhouetted environmental elements along the bottom edge (broken fences, rubble silhouettes, drifting ash/smoke wisps) *in front* of the gameplay plane, placing soldiers *inside* the world.
5. **Atmospheric Depth & Mood Transitions (`Bright/` ↔ `Pale/`)**
   - Uses existing `Bright/` and `Pale/` asset variants across `War1`–`War4` to cross-fade lighting/atmosphere as players progress through campaign chunks or as Survival waves escalate.
   - Subtle additive lighting sprites for muzzle flashes, explosions, and airstrike flares.
6. **Game Feel ("Juice")**
   - Brief white/red hit-flash on damaged entities, directional knockback impulses, ejected shell casings, trauma-based camera shake on explosions/airstrikes, and edge-of-screen directional indicators for downed teammates and incoming Witch hordes.

---

## 4. Playable Classes (Soldiers)

Players choose from **3 distinct soldier classes**. All share core movement, melee shove, infinite backup sidearm, consumable use, and downed/revive rules, differentiated by their **Primary Weapon** and **Signature Skill / Loadout**.

### 4.1 Shared Soldier Capabilities
- **Health**: Configurable base HP (e.g., `100`).
- **Movement**: Walk and Run (sprint) in 8 directions within the walkable road band; facing snaps Left or Right.
- **Primary Weapon**: Uses reloadable magazines drawn from a **finite reserve ammo pool** (replenished via Ammo Crates / Supply Drops). Reloading triggers automatically on empty magazine or manually via keybind.
- **Backup Sidearm (Pistol)**: Always available with **infinite reserve ammo** (requires magazine reloads). Lower DPS than primaries; also usable while **Downed** (*Last Stand*).
- **Melee / Shove (`Attack.png`)**: Short-range frontal shove on a brief stamina/cooldown timer. Deals light damage, applies strong knockback + brief stagger to common infected, interrupts a `Jumper` mid-leap or a `Spear` mid-charge, and creates breathing room during reloads or revives.
- **Consumable Slot**: Holds 1 healing item (**Medkit** or **Pain Pills**). Medkits can be used on self or an adjacent teammate via hold-to-interact.
- **Throwable Slot**: Holds scavenged **Frag** or **Smoke** grenades (IDF & Scout start with a baseline loadout; P90 relies on its Airstrike skill or can optionally scavenge smoke/utility — configurable in YAML).

### 4.2 Class Profiles

| Class | Primary Weapon | Firing Pattern & Ballistics | Reload Cycle (Default YAML) | Signature Skill / Utility | Tactical Role |
|---|---|---|---|---|---|
| **IDF** | Assault Rifle | 20-bullet burst; high close-range DPS with steep distance damage falloff (inaccurate at long range). | Large mag capacity (e.g., 50 bursts/mag equivalent or tuned ammo count). | **Frag & Smoke Grenades** (starts stocked; high carry cap). | Frontline horde clearer & close-quarters brawler. |
| **P90** | Balanced SMG/Rifle | 10-bullet burst; moderate DPS with consistent accuracy and low falloff at long range. | Medium mag capacity (e.g., 30 bursts/mag equivalent). | **Airstrike** (infinite uses, long cooldown; calls down explosive ordnance across the battlefield outside a safe radius around the caller). | Mid-range anchor & heavy area-clear support. |
| **Scout** | Marksman Rifle | Single high-velocity shot; **pierces every aligned infected** along its trajectory, with configurable damage reduction per pierced target. | Small mag (e.g., 20 shots/mag). | **Frag & Smoke Grenades**; penetrates `Spear` frontal guard. | Precision special-infected hunter & lane clearer. |

### 4.3 Downed (Incapacitated), Last Stand, Revive & Death
- **Downed Trigger**: Reaching `0 HP` puts the soldier into the **Downed** state instead of dying immediately.
- **Last Stand**: While downed, the soldier cannot walk normally (optional slow crawl) and automatically switches to their **infinite backup sidearm** at reduced fire rate/accuracy to defend themselves while waiting for help.
- **Bleed-Out Timer**: Downed soldiers have **30 seconds** (configurable) before dying permanently.
- **Revive**: An active teammate standing within interaction range can hold the Interact key for a short channel duration (e.g., 3s) to revive the downed soldier at **50% max HP** (configurable).
- **Strike Limit**: A soldier downed for the **3rd time** dies immediately (resettable via Medkit or Safe Room transition, configurable in YAML).
- **Match Failure**: If all living soldiers in a match are dead or downed simultaneously, the squad is wiped and the match ends in defeat (or records the final Survival run).

---

## 5. Infected Roster & Counterplay

All infected follow the same 2.5D ground-footprint rules and are tuned completely via YAML.

| Infected | Sprite Folder | Behavior & Movement | Attacks & Counterplay |
|---|---|---|---|
| **Common Infected** | `Zombie/` | Idle or wandering until alerted (sight radius, gunfire, Witch scream); then walks, runs, or jumps toward nearest reachable soldier. | Close-range claws, hits, and bites (`Attack`, `Attack_2`, `Attack_3`, `Bite`). Easily staggered by melee shoves and slowed by smoke grenades. |
| **Jumper** | `Jumper/` | Agile stalker; enters a **distinct crouched telegraph pose** on the floor before launching a high parabolic leap (`z > 0`) onto a target. | Deals heavy landing damage and **pins** the soldier (Hunter-style) until a teammate shoves or shoots it off *(in solo play, deals burst damage + knockback/stun instead of an unbreakable pin)*. Countered by sidestepping the telegraph or mid-air melee shove. |
| **Witch** | `Witch/` | Starts passive/crying in place. Becomes **startled** if approached too closely or struck by gunfire. | Emits a piercing **scream** that alerts and summons a fast-running horde from all edges of the map, then enters an enraged high-speed pursuit. High-priority target to burst down cleanly or avoid. |
| **Spear** | `Spear/` | Cognitively evolved infected armed with a spear; longer melee reach than standard infected. | Uses **`Protect.png` frontal guard** to heavily mitigate frontal IDF/P90 bullets (countered by flanking, explosive grenades, or Scout piercing shots) and executes a telegraphed **`Run+attack.png` charge thrust** (interruptible with shove). |
| **Venom** | `Venom/` | Deceptively human silhouette; maintains mid-to-long range when possible. | **Close range**: continuous corrosive **spray** damaging every aligned player in contact. **Long range**: lobs arcing corrosive **venom balls** (`z > 0`) that burst into temporary **acid puddles** on the road, denying space around craters and chokepoints. |

---

## 6. Weapons, Throwables & Loot Economy

### 6.1 Classic L4D Resource Model
- **Primary Ammo**: Finite reserve magazines. Running dry auto-switches (or prompts switch) to the infinite **Backup Sidearm**, creating meaningful tension and rewarding teamwork. A periodic **Ammo Resupply Crate** drops near the squad at an interval that scales linearly with living human players (base interval configured via `ammo_resupply_interval_sec`).
- **Throwables & Charge-to-Throw**:
  - Holding the Throw key fills a visible charge bar; releasing throws along a 3D parabolic arc (`z > 0`).
  - Short tap = safe minimum distance (never explodes right at the thrower's feet); full hold = long distance.
  - **Frag Grenade**: Detonates in an elliptical ground AoE, heavily damaging infected **and inflicting friendly fire on teammates** (configurable friendly-fire multiplier).
  - **Smoke Grenade**: Detonates into a lingering smoke cloud; deals no damage, but **stuns/dazes infected** inside/passing through (disables running and jumping so they can only walk slowly).
- **Airstrike (P90 Signature)**:
  - Infinite uses gated by a long cooldown (much longer than grenade cadence).
  - Plays flare/call-in animation (`P90/Grenade.png`), marks incoming drop zones briefly on the ground, then rains explosions across the active zone while guaranteeing a **safe clearance radius** around the P90 player.

### 6.2 Pickups & Supply Drops
| Item | Effect | Spawn Sources |
|---|---|---|
| **Ammo Crate** | Refills primary weapon reserve ammo (multi-use or per-player instance so teammates don't starve each other). | Campaign chunk loot anchors, Safe Rooms, Survival inter-wave drops. |
| **Medkit** | Restores large HP (e.g., 80% of missing HP) and resets down counter (configurable). Can be applied to **self or a teammate**. | Safe Rooms, rare chunk spawns, Survival drops. |
| **Pain Pills** | Instant use; grants temporary decaying health buffer for clutch survival during hordes. | Street chunks, Survival drops. |
| **Grenade Pack (Frag / Smoke)** | Replenishes throwable stock up to carry cap. | Street chunks, Survival drops. |

---

## 7. Combat Alignment, Collisions & Physics

### 7.1 Ground-Footprint Hitboxes
- Every soldier and infected defines a **rectangular ground footprint** spanning from their feet to slightly above their knees (`[x - halfW, x + halfW]` × `[y - halfD, y + halfD]`) plus a vertical height interval `[z, z + height]`.
- **Solid Entity-to-Entity Collision**: Soldiers and infected cannot occupy the same `(x, y)` ground footprint (unless one is airborne above the other's `z + height`, e.g., a leaping `Jumper` clearing an obstacle or entity). Collision resolution slides smoothly along unobstructed axes.
- **Depth Alignment for Attacks**:
  - A horizontal bullet or melee strike hits a target **if and only if** their ground footprints **overlap on the `Y` axis** (depth-aligned) AND the attack's `Z` elevation intersects the target's `[z, z + height]`.
  - **IDF / P90**: Each bullet hits the **first** aligned infected in its facing direction (within max range), applying distance-based damage falloff from YAML.
  - **Scout**: Ray pierces **all** aligned infected in its facing direction, applying multiplicative falloff per pierced target (`damage * falloff^n`).
  - **AoE (Grenades, Airstrike, Acid Puddles)**: Evaluated using an elliptical ground-plane distance check `((dx/rx)^2 + (dy/ry)^2 <= 1)` so blast radii match the foreshortened 2.5D road perspective.

### 7.2 Environmental Obstacles
- Streets contain **craters** (`crater1–3.png`), **giant cracks** (`cracks1–2.png`), **rubble/bricks** (`bricks1–3.png`), and **wreckage/wheels** (`wheels*.png`).
- Obstacles block ground movement (`z = 0`) for both soldiers and infected using footprint collision.
- Projectiles, bullets, and arcing grenades pass over low ground hazards (craters/cracks); `Jumper` leaps (`z > 0`) can vault over ground cracks/craters.

---

## 8. Server-Side AI Director (Dynamic Pacing)

Instead of uniform static spawning, `undying_server` runs a configurable **AI Director** state machine:

```
BUILD_UP  ──(intensity threshold / timer)──▶  PEAK (Horde & Specials)
    ▲                                                │
    └────(calm timer expires)──── RELAX ◀──(horde cleared / squad stress high)
```

- **Stress Telemetry**: Tracks squad average HP, downed count, recent damage taken, active infected count, and time since last horde.
- **Pacing Phases**:
  - `BUILD_UP`: Steady trickle of roaming infected + occasional single Special Infected.
  - `PEAK`: Coordinated horde rush from both off-screen edges + Special Infected synergy (e.g., Venom + Jumper), triggered naturally or forced immediately by a startled **Witch** or **Campaign Finale**.
  - `RELAX`: Brief breathing window where spawn pressure drops so players can reload, revive, heal, and loot crates.
- **Dynamic Player-Count Scaling**: Scales horde size, special spawn caps, and Survival escalation multipliers based on active connected players (1–4).

---

## 9. Game Modes, Map Generation & Camera

### 9.1 Supported Game Modes
1. **Campaign / Escape (Seeded Chunk-Based Linear Mode)**
   - A match generates a **deterministic, seeded sequence** of modular YAML street chunks:
     `Start Safe Room` → `N Procedural Street / Chokepoint / Set-Piece Chunks` → `Extraction Finale`.
   - Each chunk specifies its parallax theme (`War1`–`War4`), mood (`Bright` / `Pale`), obstacle placements, loot anchors, Witch/Special ambush zones, and optional crescendo trigger.
   - **Victory Condition**: Survive the Extraction Finale timer and reach the extraction zone with at least one living soldier.
2. **Clear the Zone (Bounded Arena)**
   - A multi-screen bounded street arena (2–3 screens wide) with barricaded ends where a fixed roster of infected is spawned.
   - **Victory Condition**: Eliminate 100% of infected in the zone.
   - Supports optional `circular_wrap: true` in map YAML to reproduce the original PDF's circular-buffer wrap-around arena.
3. **Survival (Endless Arena + Leaderboards)**
   - A bounded multi-screen arena (with optional `circular_wrap: true` YAML flag) where the AI Director escalates wave size, infected HP, speed, damage, and Special frequency over time.
   - Periodic **Supply Drops** spawn during brief calm windows between waves.
   - **End Condition**: Inevitable squad wipe. Tracks **Infected Killed**, **Bullets Fired**, and **Survival Time**, saving results to **3 persistent server-side leaderboards** and showing each player's rank on the post-match screen.

### 9.2 Camera & Group Leashing
- The camera smoothly tracks the horizontal centroid of all active (living/downed) soldiers, keeping the squad framed cleanly.
- In bounded arenas and linear campaigns, the camera clamps to stage edges (and enforces a soft squad-spread leash so one player cannot run multiple screens off-camera from the team).
- When `circular_wrap: true` is enabled on a map, both entity X positions and camera/parallax rendering wrap seamlessly modulo `map_width`.

---

## 10. Controls, UI/HUD & Audio

### 10.1 Controls (Classic 2.5D Belt-Scroller — Configurable in Client YAML)
| Action | Default Key | Behavior |
|---|---|---|
| Move Up / Down / Left / Right | `W A S D` (or Arrow keys) | 8-directional movement within road depth; Left/Right sets facing. |
| Sprint / Run | `Left Shift` | Increases movement speed (cannot shoot while sprinting, configurable). |
| Shoot | `J` or `Space` | Fires current weapon horizontally in facing direction (hold for auto/burst). |
| Reload | `R` | Manually reloads active weapon (also auto-reloads on empty). |
| Switch Weapon (Primary / Sidearm) | `Q` or `1` / `2` | Toggles between Signature Primary and infinite Sidearm. |
| Melee / Shove | `K` or `F` | Executes knockback shove (stamina/cooldown gated). |
| Throw Grenade / Call Airstrike | `G` (hold & release) | Hold to charge throw distance (`IDF`/`Scout`); press to trigger Airstrike (`P90`). |
| Cycle Grenade Type (Frag / Smoke) | `Tab` or `C` | Switches active throwable. |
| Interact (Revive / Loot / Heal Ally) | `E` | Tap to pick up loot; hold near downed/injured ally to revive or heal. |
| Use Healing Item (Self) | `H` | Uses equipped Medkit or Pain Pills on self. |
| Pause / Debug Cheats | `Esc` / `F1` | Opens Dear ImGui pause menu or debug/cheat overlay (when enabled on server). |

### 10.2 User Interface (`Dear ImGui` + `SDL3_ttf`)
- **Dear ImGui Screens (Inside the SDL3 Window)**:
  - **Connection & Main Menu**: Server host/port, player nickname, settings (audio volumes, keybindings, resolution).
  - **Lobby / Match Browser**: Create Match (mode, map/theme, seed, class), Join Match by unique Match ID, connected squad roster with class icons and Ready toggles.
  - **Post-Match Summary**: Victory/Defeat banner, per-player & team stats (kills, bullets fired, elapsed time, revives), and the **3 Survival Leaderboards** with player rank highlights.
  - **Debug / Cheat Panel (`F1`)**: Only active when server enables cheats; provides one-click testing tools.
- **In-Game HUD (`SDL3_ttf` + SDL3 Primitives/Sprites)**:
  - Squad panel: health bars (including temporary Pain Pill HP overlay), down-strike pips, downed bleed-out countdown bars.
  - Weapon/Loadout HUD: active weapon, magazine bursts/shots remaining, reserve ammo, throwable type & count, live throw-charge meter, Airstrike / Shove cooldown bars.
  - Match header: elapsed time, infected killed, bullets fired, current mode objective (remaining infected in *Clear the Zone*, wave counter in *Survival*, chunk progress bar in *Campaign*).
  - Off-screen edge indicators for downed teammates and startled Witches.

### 10.3 Audio (`SDL3_mixer`)
- **Data-Driven Music Playlist System**: Music is **not** hardcoded to a single file. `config/audio.yaml` maps music tracks and playlists to contexts (**Main Menu**, **Map/Theme**, and **AI Director intensity states**: calm / combat / horde / extraction finale) with smooth cross-fades and volume ducking. `media/music/default_music.mp3` serves strictly as an initial example/placeholder track until more tracks are added to `media/music/`.
- **Sound Effects**: Distinct SFX mapped via `config/audio.yaml` for IDF/P90/Scout/Pistol shots, reload, empty click, melee shove, grenade pin/bounce/explosion, smoke hiss, airstrike whistle, Witch scream, Jumper leap, Venom spray/acid, hit/hurt/downed cues, pickup/revive cues.
- **Audio Saturation Protection**: Strict voice-limiting and per-event-type cooldown throttling (e.g., max simultaneous gunshot/explosion channels + distance attenuation from camera center) so massive hordes never clip or overwhelm audio output.

---

## 11. Extensibility Architecture & Future Skill Tree Readiness

The codebase must be architected from Day 1 so adding new **soldier classes**, **weapons**, **infected archetypes**, **maps/chunks**, **music tracks**, and a future **skill tree** requires minimal code churn.

### 11.1 Data-Driven Content Registries
- **No Hardcoded Entity Type Switches**: Instead of hardcoding fixed `enum class SoldierType { IDF, P90, SCOUT }` or `enum class EnemyType` switches across gameplay and rendering, definitions are loaded at startup into a shared `ContentRegistry` from modular YAML directories:
  - `config/soldiers/*.yaml` (stats, sprite folder, animation metadata, default primary/sidearm/throwables, signature ability ID)
  - `config/weapons/*.yaml` (fire mode: `burst`, `single_pierce`, `semi_auto`, etc.; damage, falloff curve, mag/reserve, reload time, SFX & VFX IDs)
  - `config/enemies/*.yaml` (stats, sprite folder, AI behavior profile IDs, attack modules, spawn cost/weight for AI Director)
  - `config/maps/*.yaml` & `config/chunks/*.yaml` (arena/chunk layouts, parallax themes, music playlist ID)
  - `config/audio.yaml` (music playlists & SFX bank)
- **Composable Behavior Modules**: Weapon firing modes, soldier signature skills (e.g., `airstrike`, `grenade_kit`), and infected AI behaviors (e.g., `melee_chaser`, `leap_pinner`, `scream_summoner`, `frontal_guard_charger`, `corrosive_spitter`) are registered by string ID in clean C++ factories. Adding a variant soldier or enemy that reuses existing mechanics requires **zero C++ changes** (just a YAML file + sprites); adding a brand-new mechanic means registering one self-contained behavior module.
- **Network ID Mapping & Content Hash**: `ContentRegistry` deterministically assigns compact `uint16_t` runtime IDs sorted by string key and computes a content manifest hash verified on client-server handshake so wire payloads stay tiny while preventing content mismatches.

### 11.2 Future Skill Tree & Progression Hooks
Even though the skill tree UI and XP loop are out of scope for v1, the core simulation must expose clean extension points so a skill tree plugs in without refactoring combat or networking:
- **Stat Modifier Pipeline (`StatBlock`)**:
  - Every gameplay stat (max HP, move speed, sprint speed, reload time, magazine size, damage, falloff, shove cooldown/knockback, revive speed, grenade radius, airstrike cooldown, etc.) is computed as:
    `effective = (base + sum(flat_bonuses)) * product(multipliers)`
  - Modifiers are tagged by source (`BaseConfig`, `TemporaryBuff` such as Pain Pills, and future `SkillNode`), making buffs and skill-tree perks share the exact same evaluation path.
- **Combat & Lifecycle Event Hooks (`ModifierHook`)**:
  - Entities support attaching lightweight passive/triggered hooks invoked by the server simulation at key moments: `on_shoot`, `on_reload_complete`, `on_hit_dealt`, `on_kill`, `on_damage_taken`, `on_shove`, `on_revive`, `on_downed`, `on_wave_start`.
  - Examples enabled effortlessly later: *"Reload 20% faster after a shove"*, *"Kills restore 5% stamina"*, *"Reviving grants both players brief damage reduction"*, or *"Scout piercing rounds ignite targets"*.
- **Player Profile & Loadout Snapshot**:
  - Lobby/match join packets include an extensible player loadout payload (currently `soldier_id`, designed to carry `unlocked_skill_ids[]` in the future), backed by an abstracted server/client `ProfileRepository` alongside leaderboard persistence.

---

## 12. Configuration (YAML), Cheats & Testing

### 12.1 YAML Configuration Files (`yaml-cpp`)
No gameplay tuning constant may be hardcoded in C++.
- `config/server.yaml`: listen port, max concurrent matches, tick rate, snapshot rate, persistence directory, `enable_cheats` flag, content root paths.
- `config/gameplay.yaml`: global combat/physics/downed rules, AI Director pacing curves, and loot drop tables.
- `config/soldiers/*.yaml`, `config/weapons/*.yaml`, `config/enemies/*.yaml`: modular entity and weapon manifests loaded into `ContentRegistry`.
- `config/maps/*.yaml` & `config/chunks/*.yaml`: arena dimensions, `circular_wrap` toggle, walkable `[road_y_min, road_y_max]`, parallax layer definitions (`Bright` & `Pale`), obstacle placements, loot anchors, music playlist reference, and spawn zones.
- `config/audio.yaml`: music playlists (menu, per-map, per-Director intensity) and SFX channel/throttling rules.
- `config/client.yaml`: window resolution, fullscreen/vsync, audio volumes, keybindings, last connected server.

### 12.2 Developer & QA Cheats
Enabled only when `enable_cheats: true` in `config/server.yaml`; triggered via the Dear ImGui Cheat Panel (`F1`) or chat/hotkeys, validated server-side:
- Toggle **God Mode** (invulnerability)
- Toggle **Infinite Ammo & Zero Cooldowns**
- **Set Soldier HP = 1** (rapidly test downed, revive, and 3-down death flow)
- **Kill All Active Infected** (instant Clear the Zone / wave advance test)
- **Spawn Specific Infected** (any registered enemy ID from `ContentRegistry`) at cursor/front of player
- **Spawn Supply Drop** (Ammo / Medkit / Pills / Grenades)
- **Skip Wave / Jump to Next Campaign Chunk / Trigger Extraction Finale**

### 12.3 Automated Testing Requirements
Automated tests must run headlessly via `ctest` / `undying_tests` with zero SDL window dependency:
1. **Protocol & Serialization Tests**: Round-trip encode/decode of every client command, server snapshot, lobby message, content-hash handshake, and error frame (using fake/in-memory or loopback transport).
2. **Persistence & Leaderboard Tests**: Saving, loading, sorting, tie-handling, and corruption-resilience for the 3 Survival rankings (kills, bullets fired, survival time).
3. **2.5D Collision & Combat Alignment Tests**: Footprint overlap, depth-alignment hit/miss cases (matching the PDF reference diagrams), Scout piercing falloff, obstacle blocking, `z`-elevation clearance, and circular-wrap coordinate math.
4. **Content Registry, StatBlock & Director Determinism Tests**: Loading modular YAML manifests, deterministic ID/hash generation, `StatBlock` modifier stacking, seeded campaign chunk reproducibility, and AI Director `BUILD_UP → PEAK → RELAX` transitions.

---

## 13. Existing Asset Inventory & Gaps

### Already Present in `media/`
- **Soldiers (`media/characters/{IDF,P90,Scout}/`)**: `Idle`, `Walk`, `Run`, `Attack` (melee), `Shot_1`, `Shot_2`, `Recharge`, `Hurt`, `Dead`, plus `Grenade` (all 3), `Explosion` (`IDF`), `Smoke` (`Scout`).
- **Infected (`media/characters/{Zombie,Jumper,Witch,Spear,Venom}/`)**: Full animation sets including `Bite`/`Eating`, `Jump`, `Protect`, `Run+attack`, `Fall`, `Attack_1a`/`Attack_2`/`Attack_3`.
- **Parallax Environments & Obstacles (`media/backgrounds/War1–4/{Bright,Pale}/`)**: Skies, sun/moon, multi-depth ruins/houses, walls, fences, trees, roads, **craters (`crater1–3.png`)**, **cracks (`cracks1–2.png`)**, **rubble (`bricks1–3.png`)**, and **wreckage (`wheels*.png`)**.
- **Music (Example Placeholder)**: `media/music/default_music.mp3` (placeholder track; future tracks drop into `media/music/` and register via `config/audio.yaml`).

### Assets Still Needed (Planned)
- **Music Expansion**: Additional menu, ambient street, horde combat, and extraction finale tracks under `media/music/`.
- **SFX Pack**: Gunshots (IDF, P90, Scout, Pistol), reload, melee shove, explosions, smoke, airstrike whistle, Witch scream, Jumper screech, Venom spit/sizzle, hurt/downed/revive/pickup cues.
- **Fonts**: Clean readable pixel/military TTF font for `SDL3_ttf` HUD & Dear ImGui styling.
- **VFX & World Prop Sprites**: Acid puddle loop, airstrike target reticle/flare, muzzle flash glow, pickup crates (Ammo, Medkit, Pills, Grenade), Safe Room door / extraction beacon.

---

## 14. Suggested Implementation Milestones

1. **Milestone 0 — Portable Repo & Tooling (`vendor/`)**: Clean up prototype files, populate `vendor/` with self-contained dependencies (`SDL3`, `SDL3_mixer`, `SDL3_ttf`, `Dear ImGui`, `yaml-cpp`, networking lib, test lib), configure CMake targets (`common`, `server`, `client`, `tests`), asset/config staging, and initial `ContentRegistry` + `StatBlock` skeleton.
2. **Milestone 1 — 2.5D Renderer & Local Sandbox**: Implement `(x, y, z)` projection, ground-anchor Y-sorting, contact shadows, depth scaling, multi-layer + foreground parallax, `Bright`/`Pale` blending, data-driven sprite animation loader, and `config/audio.yaml` music player.
3. **Milestone 2 — Authoritative Server & Multiplayer Core**: Binary protocol + content-hash handshake, lobby/Match ID flow, Dear ImGui lobby UI, fixed-tick server loop, snapshot sync + client interpolation, and protocol unit tests.
4. **Milestone 3 — Full Combat, Specials & AI Director**: Registry-driven soldiers/weapons, finite primary + infinite sidearm, melee shove, throwables & airstrike, downed/revive loop, composable infected AI behaviors, `StatBlock`/hook integration, and AI Director + collision tests.
5. **Milestone 4 — Modes, Seeded Campaigns, Loot & Persistence**: Chunked Campaign mode, Clear the Zone, Survival with escalating waves & 3 persistent leaderboards, pickups/supply drops, and persistence/determinism tests.
6. **Milestone 5 — Audio, Polish & Cheats**: Throttled SFX mixer, dynamic music cross-fading, visual juice (hit-flash, knockback, screen shake, off-screen indicators), Dear ImGui cheat panel, YAML balancing pass, and cross-machine build verification.
