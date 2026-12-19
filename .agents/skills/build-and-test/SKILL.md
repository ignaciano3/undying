---
name: build-and-test
description: >-
  Use this skill when configuring, building, running Catch2 tests, adding new
  unit tests, launching the local server or client, or packaging a Release
  build for Undying.
---

# Build, Test, and Run Undying

All dependencies are vendored as git submodules under `vendor/`. If building from a fresh clone without submodules, run `git submodule update --init --recursive --depth 1` first.

## Standard Dev Build & Test

```bash
# Configure (once, or when adding new source files if not auto-reconfigured)
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo

# Build all targets (undying_common, undying_server, undying_client, undying_tests)
cmake --build build -j

# Run all Catch2 tests (57 tests, < 1s)
ctest --test-dir build --output-on-failure
```

Filter specific tests:

```bash
ctest --test-dir build -R "<regex>" --output-on-failure
# or directly via Catch2:
./build/tests/undying_tests "<test name or tag>"
```

## Adding a Unit Test

1. Add `tests/test_<area>.cpp` and list it in `tests/CMakeLists.txt` under `add_executable(undying_tests ...)`.
2. `undying_tests` links `Undying::Common`, `Undying::ServerLib`, `ENet::ENet`, and `Catch2::Catch2WithMain`.
3. To test pure-logic client modules (no SDL renderer dependency), compile their `.cpp` directly inside `undying_tests` in `tests/CMakeLists.txt` (same pattern as `DefeatCinematic.cpp`, `ExtractionCinematic.cpp`, `ZoneClearCinematic.cpp`, and `Camera25D.cpp`).
4. Use `UNDYING_TEST_CONFIG_DIR` to load the real `config/` directory in tests.
5. Rebuild and run `ctest --test-dir build --output-on-failure`.

## Running Server and Client Locally

Every build invokes `undying_stage_runtime_files`, copying `config/` (and `media/` for the client) next to the compiled executables, so config/media edits take effect after rebuilding.

```bash
./build/src/server/undying_server   # Default UDP port 7777 (config/server.yaml)
./build/src/client/undying_client   # Default 1920x1080 (config/client.yaml)
```

Optional CMake flags: `-DUNDYING_BUILD_CLIENT=OFF`, `-DUNDYING_BUILD_SERVER=OFF`, `-DUNDYING_BUILD_TESTS=OFF`.

## Release Packaging (CPack)

```bash
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j
ctest --test-dir build-release --output-on-failure
cpack --config build-release/CPackConfig.cmake -B dist
```
