# ECS-first runtime

Veingine separates *runtime state* (one ECS world per simulation) from
device/transport resources. No gameplay object manager or separate render
scene, no UI-specific global world. Register component IDs during initialization.
The same entity can own Transform, MeshRenderer, AudioSource, ScriptInstance,
NetworkIdentity, and user components. Dependencies use ecs_require.
Low-level GPU objects, SDL callback/mixer, LuaJIT VM, TCP/UDP socket, RPC endpoint,
job pool, AssetServer and per-system scratch remain explicit owned resources, not fake
entities. Their raw APIs are useful for standalone tools and backend tests.

## Systems and order

Use [schedule](schedule.md), with explicit read/write declarations for
parallel-safe systems, or exclusive owner-thread callbacks for external
device/VM/socket state. Suggested frame sequence:

1. Fixed: script/gameplay, simulation data updates.
2. Update: propagate local→global transforms; update audio; process authorized
   network snapshots/input and update UI data. Arrange dependencies explicitly
   to fit the application's direction of authority and latency.
3. Render: extract 3D/2D components from world, layout/interact/draw ECS UI,
   present. Keep the GL owner thread. Recompute hierarchy after moving an
   entity and before any audio/render consumer.

See [scene](scene.md), [ECS](ecs.md), [UI ECS](ui_tree.md).

## Audio ECS

`veingine::audio` owns the ECS audio system and mixer; depends on scene. AudioSource requires
AudioPlayback and identity Transform. Listener is a tag requiring Transform.
Configure clip AssetHandle (a resident AudioClipId), volume/pan/bus, requested/loop/spatial and reference/max
distances; increment revision for explicit replay. System-owned AudioPlayback
exposes runtime handle and status; don't write its bookkeeping members.
Create one control system per world/mixer and update after hierarchy. It uses
the listener/entity transforms, moves live spatial sources, changes gain/bus
under one mixer lock, stops voices whose source/component/entity disappears
at next update, and doesn't restart a completed one-shot unless explicitly
requested again. Voice capacity is bounded; unavailable request reports
Rejected and retries. The active binding list is backend resource cleanup,
not a second scene. Destroy the system before world and mixer; PCM AssetServer must release clips before mixer destruction. Mixer-local
handles now include stable owner ID (foreign or destroyed mixer handle rejected).

## Lua ECS

`veingine::script` owns ECS script instances and LuaJIT VM; depends on schedule. ScriptInstance holds a callback AssetHandle, execution phase, order and enabled flag. AssetServer owns a pinned ScriptRef via callback_asset_loader in the borrowed VM. Release assets before destroying VM.
System snapshots entity/ref pairs in bounded memory, sorts order then entity
ID, revalidates before each protected callback (native callback may change
ECS structure or despawn other entities). Arguments are local entity index,
generation and delta seconds. Native mod bindings use the existing LuaJIT C
API and authorized ECS operations. No arbitrary memory access from Lua.
Use script_system_callback as an exclusive system. Failure stops subsequent
systems, preserves exact error; even a native C callback catching the
instruction budget error now reports SCRIPT_BUDGET to caller. No VM per
entity, no hidden script object world.

## Network ECS

`veingine::net` owns ECS replication codecs and sockets; depends on ECS. The session module provides snapshot transport helpers without a dependency cycle. NetworkIdentity is application
assigned stable nonzero u64, independent of world-local entity/component IDs.
Field schema maps caller-defined wire IDs to ECS component IDs, explicit
fixed-size encode/decode callbacks. Wire order is big-endian: u64 sequence,
u32 entity count, and for each sorted identity u64 ID, u32 field count, then
ordered u32 field ID and codec-defined bytes. No raw struct/pointer bytes.

Encode snapshot from ECS query; decode validates entire packet, IDs, field
order, sizes, codec and capacity into aligned staged patches before publishing
existing component data. Duplicate identities, malformed/truncated/trailing
data, unknown target and old/replayed sequence reject without mutation.
One receiver per authoritative stream; bind/authorize peers before accepting
messages. Reliable session helpers send/receive actual payload; do not poll a
session independently if RPC already owns its poll loop. RPC users can pass
authorized payloads into replica_apply. No network thread touches ECS storage.
No remote entity structural edits: caller explicitly creates/despawns
authorized mirrored entities (server/client worlds naturally separate).
Delta compression, interest management, prediction/reconciliation, lifecycle
replication messages and authenticated public transport are future work.
The codecs are pure functions and may not mutate the world.

## Verified example

```sh
cmake -S examples/runtime -B /tmp/vein-runtime -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/vein-runtime -j2
ctest --test-dir /tmp/vein-runtime --output-on-failure
/tmp/vein-runtime/veingine_runtime_demo
```

The example uses a single AssetServer for mesh, sprite texture, PCM and Lua callback, and binds only ephemeral localhost TCP. One ECS entity has mesh,
audio, script and network data: Lua modifies Transform and Counter in fixed
system; hierarchy and audio systems are updated, state crosses real TCP to a
second world with its own local IDs, received Counter drives Node width in
the ECS UI, GPU draws mesh instances + sprite + UI. `--smoke` checks six
replicated ticks, actual stereo PCM, one 3D and one 2D batch, and overlay pixel.
It's a diagnostic example (not a game/production multiplayer peer); its
bounded synchronous localhost pump and offline PCM are for deterministic
verification, not a recommendation to block game frames in production.

The visible runtime example feeds real SDL monotonic time into the main loop, paces only the remaining frame time, and pumps local networking without waiting for a peer reply in a render frame. The synthetic time and bounded reply wait are used only by the deterministic smoke test. Native Lua entity indices/generations are checked for finite, integral uint32 values before conversion.
