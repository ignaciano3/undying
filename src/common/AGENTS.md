# `src/common/` — Shared Core (`undying_common`)

Headless static library (`Undying::Common`) linked by the server, client, and test suite. Depends **only** on `yaml-cpp::yaml-cpp` — never add SDL or ENet dependencies here.

## Modules

- `math/Vec3.hpp` — `Vec3`, `FootprintBox` (`aligned_in_depth`, `aligned_for_headshot`, `overlaps_elevation`, `collides_with`, `within_elliptical_aoe`), `wrap_x`, `wrapped_delta_x`.
- `math/Projection25D.hpp` — `DepthBand` (normalized depth, perspective scale, Z-height shadow scale/alpha), `ScreenPoint`, `project_world_to_virtual`.
- `stats/StatBlock.hpp` — `StatId`, `ModifierSource`, `StatModifier`, `StatBlock` evaluating `(base + flat_sum) * mult_prod`.
- `content/ContentTypes.hpp` — plain structs for YAML definitions: `WeaponDef`, `SoldierDef`, `EnemyCategory`, `EnemyDef` (with extensible `params` map), `ParallaxLayerDef`, `ObstaclePlacement`, `ThreatDef`, `DifficultyPreset`, `MapDef`, `ChunkDef`, `ProjectileDef`, `AudioPlaylistDef`, `AudioConfig`, `ServerConfig`, `GameplayConfig`, `PlayerLoadout`.
- `content/ContentRegistry.{hpp,cpp}` — deterministic YAML loader (sorted by ID; maps sorted by `threat.spawn_mult` then ID), reference validation (weapons, audio playlists, 4 required projectiles, `largest_walkable_gap >= 50.0f`), and 64-bit FNV-1a `manifest_hash()` (includes IDs + key structural fields like `fire_mode`, `signature_skill_id`, `behavior_profile`, `category`, `visual_kind`, `role`).
- `net/Protocol.{hpp,cpp}` — `kProtocolVersion` (`8`), channel constants (`kChannelReliable = 0`, `kChannelUnreliable = 1`), `kBotPlayerIdBase` (`0x40000000u`), `MsgType`, gameplay enums (`GameMode`, `Difficulty`, `DirectorPhase`, `NetEntityKind`, `NetAnimState` + `net_anim_clip()`, `NetProjectileKind` + `net_projectile_id()`, `NetHazardKind`, `NetPickupKind`, `NetConsumableKind`, `CombatEventKind`, `CheatAction`, `InputFlags`), message structs, `ByteWriter`/`ByteReader`, and `encode_*`/`decode_*`.
- `world/CampaignGenerator.{hpp,cpp}` — deterministically stitches modular `ChunkDef` entries into `GeneratedCampaign` (`safe_room_start` -> `kDefaultCampaignMiddleChunks` = 5 middle chunks -> `extraction_finale`).
- `world/MapSpatial.{hpp,cpp}` — `map_delta_x`, `find_blocking_obstacle`, `collides_any_obstacle`, `find_clear_spawn`, and `repeat_map_horizontally` (mirrors odd tiles to reduce repetition while keeping walkable gaps).

## Invariants

- **Wire format**: bump `kProtocolVersion` whenever any serialized field, order, or enum meaning changes. Every `decode_*` function must safely bounds-check via `ByteReader` and reject empty, truncated, or corrupted packets (verified in `tests/test_protocol.cpp`).
- **Determinism**: `ContentRegistry::manifest_hash()` and `CampaignGenerator::generate()` must stay deterministic across machines and platforms — server and client reject mismatched hashes during handshake.
- **Map safety**: every map and chunk must maintain `largest_walkable_gap >= 50.0f` across X.
