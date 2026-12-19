---
name: add-game-content
description: >-
  Use this skill when adding, editing, or tuning YAML-driven content in Undying:
  soldiers, weapons, enemies, projectiles, maps, campaign chunks, or audio
  playlists and SFX.
---

# Add or Tune Game Content

Undying loads all content deterministically from YAML under `config/` via `ContentRegistry` (`src/common/content/ContentRegistry.cpp`).

## 1. Choose the Right Config Location

| Content | Path | Example / Key Fields |
| :--- | :--- | :--- |
| Weapon | `config/weapons/<id>.yaml` | `idf_rifle.yaml` — `id`, `fire_mode` (`burst` / `single_pierce` / `semi_auto`), `damage`, `close_range`, `max_range`, `long_range_damage_multiplier`, `bullets_per_burst`, `magazine_capacity`, `max_reserve_ammo` (`< 0` = infinite), `reload_time_sec`, `fire_cooldown_sec`, `pierces_targets`, `pierce_falloff`, `pierces_frontal_guard`, `sfx_shot`, `sfx_reload` |
| Soldier | `config/soldiers/<id>.yaml` | `idf.yaml` — `id`, `sprite_dir`, `max_health`, `walk_speed`, `sprint_speed`, `footprint_half_w`, `footprint_half_d`, `height`, `primary_weapon`, `sidearm_weapon`, `signature_skill` (`grenade_kit` / `airstrike`), `starting_frag_grenades`, `starting_smoke_grenades`, `max_grenades`, `skill_cooldown_sec` |
| Enemy | `config/enemies/<id>.yaml` | `jumper.yaml` — `id`, `sprite_dir`, `behavior_profile`, `category` (`normal` / `uncommon` / `rare` / `boss`), stats, `director_cost`, extensible `params:` map |
| Projectile | `config/projectiles/<id>.yaml` | `frag_grenade.yaml` — damage, blast radii, hazard duration/DPS, knockback, throw ballistics / airstrike drop pattern, AI safety margins, visual properties |
| Map | `config/maps/<id>.yaml` | `war_street_arena.yaml` — `theme_dir`, `music_calm_playlist`, `music_horde_playlist`, `width`, `road_y_min`, `road_y_max`, `circular_wrap`, `threat`, `layers` (`bright`/`pale`/`scroll_factor`/`foreground`), `obstacles` |
| Campaign Chunk | `config/chunks/<id>.yaml` | `barricade_street.yaml` — `role` (`safe_room_start` / `street` / `chokepoint` / `extraction_finale`), `theme_dir`, `mood`, `width`, `road_y_min`, `road_y_max`, `loot_anchor_count`, `obstacles` |
| Audio | `config/audio.yaml` | `playlists:` (referenced by map `music_calm_playlist` / `music_horde_playlist`) and `sfx:` (referenced by weapon `sfx_shot` / `sfx_reload`) |

Global tuning lives in `config/gameplay.yaml` (depth scaling, downed/revive, shove, ammo resupply interval, `survival_map_repeats`, and 4 difficulty presets).

## 2. Follow Asset Conventions

- **Character sprites**: horizontal square-frame PNG strips under `media/characters/<Name>/*.png`. `SpriteAnimationSet::load_directory()` auto-discovers every PNG in the directory. Match clip stems to `net_anim_clip()` in `src/common/net/Protocol.hpp` (`Idle`, `Walk`, `Run`, `Shot_1`, `Recharge`, `Attack`, `Grenade`, `Jump`, `Hurt`, `Dead`, `Protect`, `Eating`, `Attack_2`).
- **Backgrounds**: `media/backgrounds/<Theme>/Bright/*.png` and matching `Pale/*.png` for mood cross-fading.
- **Audio**: drop music into `media/music/` and SFX into `media/sfx/`, then register them in `config/audio.yaml`.

## 3. Respect Validation & Hash Rules

`ContentRegistry::validate_references()` throws at startup if:
- Any map or chunk has `largest_walkable_gap(...) < 50.0f` across X.
- A soldier references an unknown `primary_weapon` or `sidearm_weapon`.
- A map references an unknown `music_calm_playlist` or `music_horde_playlist`.
- Any of the 4 required projectiles is missing: `frag_grenade`, `smoke_grenade`, `airstrike_bomb`, `venom_ball`.

`compute_manifest_hash()` hashes content IDs and structural fields (`fire_mode`, `signature_skill_id`, `behavior_profile`, `category`, `visual_kind`, `role`). Client and server must load matching configs to pass the handshake.

## 4. Know When C++ Changes Are Needed

- **YAML-only** works for new soldiers using existing `signature_skill` values (`grenade_kit`, `airstrike`), new weapons using existing `fire_mode` values, new enemies using existing `behavior_profile` values (`melee_chaser`, `leap_pinner`, `scream_summoner`, `frontal_guard_charger`, `corrosive_spitter`), and new maps/chunks/audio.
- **New enemy behavior profile**: wire it in `src/server/ai/EnemyAI.cpp` and `src/server/MatchRoom.cpp` (and keep tunables in `params:`, read via `enemy_param()`).
- **New soldier signature skill**: wire it in `src/server/MatchRoom.cpp` and `src/server/ai/SoldierAI.cpp`.
- **New projectile kind** beyond the 4 required ones: update `NetProjectileKind` in `src/common/net/Protocol.hpp`, `ProjectileVisualKind` in `src/client/render/Renderer25D.hpp`, and `validate_references()` / `projectile_def_for()` if needed.

## 5. Verify

```bash
cmake --build build -j               # Restages config/ and media/ next to binaries
ctest --test-dir build --output-on-failure
```

Check that `tests/test_content_registry.cpp` passes (and run the campaign/combat tests if adding maps, chunks, or enemies).
