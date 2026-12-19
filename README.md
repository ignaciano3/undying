# Undying

A 2.5D cooperative zombie survival shooter built in **ISO C++23** with **SDL3**, **SDL3_mixer**, **SDL3_ttf**, **Dear ImGui**, **ENet**, **yaml-cpp**, and **Catch2**.

See [docs/GAME_REQUIREMENTS.md](docs/GAME_REQUIREMENTS.md) for the full Game Requirements Document.

## Cloning & Building (Portable on Any Machine)

All third-party libraries are vendored as git submodules under `vendor/` (including SDL3's vendored FreeType and built-in MP3/OGG/WAV/FLAC audio decoders), so no pre-installed game libraries are required beyond CMake and a C++23 compiler (and standard platform display/audio dev headers on Linux).

```bash
git clone --recursive <repo-url>
cd undying

# If you cloned without --recursive:
git submodule update --init --recursive --depth 1

# Configure & build all targets (common, server, client, tests)
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j

# Run automated tests
ctest --test-dir build --output-on-failure
```

## Running

```bash
# SDL3 game client (1920x1080 default, configured in config/client.yaml)
# Click "Play Solo / Host Local Game" to auto-start an embedded local server
# for Clear the Zone, Survival, and Campaign (LAN friends can join your IP).
./build/src/client/undying_client

# Optional standalone headless server (default UDP port 7777, config/server.yaml)
./build/src/server/undying_server
```

## Controls

| Action | Key(s) |
| :--- | :--- |
| Move (2.5D X/Y) | `W A S D` or Arrow Keys |
| Sprint | `Shift` |
| Shoot | `J` or `Space` |
| Reload | `R` |
| Melee Kick / Shove | `K` or `F` |
| Frag / Smoke Grenade or P90 Airstrike | Hold & Release `G` (`Tab` / `C` to cycle Frag/Smoke) |
| Switch Primary / Infinite Sidearm | `Q` |
| Pickup / Hold to Revive or Heal Ally | `E` |
| Use Medkit / Pain Pills | `H` |
| Match Controls, Audio & Developer Cheats | `F1` (`enable_cheats: true` in `config/server.yaml`) |
| Toggle 2.5D Footprint Debug Overlay | `F2` |

## Game Modes & Persistent Leaderboards

- **Clear the Zone**: Push right through escalating waves (including a guaranteed passive Witch) to eliminate all infected. Victorious runs are ranked by **Fastest Clear Time**, **Top Infected Killed**, and **Top Bullets Fired**.
- **Survival**: Endless AI Director waves with progressive special infected unlocks and periodic supply drops. Ranked by **Longest Survival Time**, **Top Infected Killed**, and **Top Bullets Fired**.
- **Campaign**: Seeded procedural multi-chunk street run from Safe Room to an Extraction holdout finale. Victorious extractions are ranked by **Fastest Extraction**, **Top Infected Killed**, and **Top Bullets Fired**.

## Extending Content

All soldiers, weapons, enemies, maps, chunks, gameplay tuning, SFX, and music playlists are data-driven via YAML under `config/`:
- `config/soldiers/*.yaml`
- `config/weapons/*.yaml`
- `config/projectiles/*.yaml` (grenade/airstrike/venom damage, blast radii, hazards, visuals)
- `config/enemies/*.yaml`
- `config/maps/*.yaml` & `config/chunks/*.yaml`
- `config/gameplay.yaml`, `config/server.yaml`, `config/client.yaml`
- `config/audio.yaml` (drop custom music tracks into `media/music/` or SFX into `media/sfx/`)

## Packaging & Releasing (GitHub Releases)

To build a stripped Release package locally into `dist/`:

```bash
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j
ctest --test-dir build-release --output-on-failure
cpack --config build-release/CPackConfig.cmake -B dist
```

Pushing a version tag matching `v*` triggers [`.github/workflows/release.yml`](.github/workflows/release.yml), which builds and tests Linux (`x86_64`), Windows (`x86_64`), and macOS (`arm64`) release archives, generates `SHA256SUMS.txt`, and publishes a GitHub Release:

```bash
git tag v0.1.0
git push origin v0.1.0
```

You can also trigger the workflow manually from the GitHub Actions tab (**Run workflow**) to produce dry-run build artifacts without creating a release.

### Publishing to itch.io (Automated via `butler`)

Each release archive includes a generated `.itch.toml` manifest (configured from [`packaging/itch.toml.in`](packaging/itch.toml.in)) that launches `undying_client` on **Play** and exposes `undying_server` as a secondary action in the itch.io app.

To enable automatic uploads to itch.io on every `v*` tag (and optional manual runs with **publish_itch** checked):

1. Create your project page on itch.io and note its target `<username>/<project>`.
2. Generate a `butler` API key in your itch.io **Account Settings → API keys**.
3. In your GitHub repository **Settings → Secrets and variables → Actions**:
   - Add **Secret** `BUTLER_API_KEY` with your itch.io API key.
   - Add **Variable** `ITCH_TARGET` with `<username>/<project>`.

Each platform build (`:linux`, `:windows`, `:osx`) installs its runtime files (with `.itch.toml` at the package root) and pushes directly to itch.io via `butler` as soon as its tests and packaging finish — ahead of the aggregated GitHub Release, so one OS failing does not hold back the others. Until both `BUTLER_API_KEY` and `ITCH_TARGET` are set, the upload step skips cleanly without failing builds or GitHub Releases.
