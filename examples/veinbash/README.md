# Veinbash

Multiplayer/singleplayer dark fantasy 3D RTS on Veingine. [Design](DESIGN.md), [roadmap](ROADMAP.md), [progress](PROGRESS.md).

Status: early implementation of shared game simulation and content loading. This is not a playable 3D build yet. The initial headless regression loads a Lua scenario through the engine AssetServer, creates two players and validates arbitrary initial headquarters placement, collisions of building footprints, ownership and derived scene transforms. Other game systems are not yet implemented. Test scenarios under `tests/fixtures/` contain test values and references only, not production balance or art.

Standalone build:

```sh
cmake -S examples/veinbash -B /tmp/veinbash -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/veinbash -j2
ctest --test-dir /tmp/veinbash --output-on-failure
```

Game code is separate from all engine modules. `content` owns validation of game definition schema and registers a custom resource type with AssetServer, which owns IO/queues/arena and publication. `world` owns authoritative game ECS operations; it borrows immutable validated content with explicit lifetime. A borrowed AssetServer payload is only valid during a read-only phase; the current tests freeze the server until world teardown. Runtime will resolve stable handles on appropriate phase boundaries instead of retaining raw views across reload/pump.

No gameplay type-count constants; resource/actor/building/start definitions are sorted by validated stable keys and packed into immutable arrays with a single string pool. Runtime instances store dense indices, not strings. Lua describes the definitions; the loader executes it in a bounded restricted VM. A new mechanic may require a new system or schema, but existing types can be extended in data without a C++ dispatch by name. No direct production file reader bypasses AssetServer. The version-1 schema is intentionally confined to the first features: not yet a full race, ability, recipe, item or scripting API.

The independent 100k synthetic core scale benchmark is documented in [loop_jobs](../loop_jobs/README.md); it is not a measure of game simulation or FPS.
