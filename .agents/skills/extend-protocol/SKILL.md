---
name: extend-protocol
description: >-
  Use this skill when adding or modifying ENet network messages, world snapshot
  fields, combat events, input flags, lobby requests, or cheat commands in
  Undying.
---

# Extend the Network Protocol

All wire messages are hand-serialized binary packets defined in `src/common/net/Protocol.hpp` and `src/common/net/Protocol.cpp`.

## Steps

1. **Declare schema and API** in `src/common/net/Protocol.hpp`:
   - Add/update `MsgType`, gameplay enums, `InputFlags`, `CheatAction`, or payload structs (`NetEntityState`, `WorldSnapshotMsg`, `CombatEventMsg`, etc.).
   - Declare `encode_<name>` and `decode_<name>`.
   - Increment `kProtocolVersion` whenever the wire format changes (currently `8`).
2. **Implement serialization** in `src/common/net/Protocol.cpp`:
   - Use `ByteWriter` and `ByteReader`.
   - Bounds-check every vector count, string length (`max_len`), and enum value during decode so truncated or corrupted buffers cleanly return `std::nullopt`.
3. **Select the correct ENet channel**:
   - `kChannelReliable` (`0`) for handshake, lobby, pause, cheats, combat events, leaderboards, and match results.
   - `kChannelUnreliable` (`1`) for high-frequency `ClientInputMsg` and `WorldSnapshotMsg`.
4. **Wire the server**:
   - Route incoming/outgoing messages in `src/server/GameServer.{hpp,cpp}`.
   - Read/populate simulation state in `src/server/MatchRoom.{hpp,cpp}` (and `src/server/SimTypes.hpp` if adding actor/room state).
5. **Wire the client**:
   - Add send/receive handling in `src/client/net/NetworkClient.{hpp,cpp}`.
   - Consume snapshots, events, or new flags in `src/client/net/MultiplayerScene.{hpp,cpp}` (and ImGui UI under `src/client/ui/` if user-facing).
6. **Add unit tests** in `tests/test_protocol.cpp`:
   - Test round-trip encode -> decode for every new/modified message or field.
   - Test empty, truncated, and corrupted buffers returning `std::nullopt`.
7. **Build and verify**:
   ```bash
   cmake --build build -j
   ctest --test-dir build --output-on-failure
   ```
   Remember that any connected server and client must be rebuilt together once `kProtocolVersion` changes.
