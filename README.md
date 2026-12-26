# Veingine

Standalone procedural C++20 game-engine library. No game-specific IDs, assets, STL containers or object hierarchy.

## Contributors

- [zxcvlad78](https://github.com/zxcvlad78) — project owner and developer.
- dot (OpenAI AI assistant) — development, testing and documentation.

See [CONTRIBUTORS.md](CONTRIBUTORS.md).

## License

Original Veingine source code is licensed under **GPL-3.0-only**; see [LICENSE](LICENSE). Third-party libraries, fonts, recordings and other separately licensed assets retain their respective licenses and notices. No redistribution rights are asserted for recordings or other assets whose provenance is unresolved. Such assets are not eligible for public release until cleared or replaced.

## ECS-first architecture

The engine runtime uses one ECS world for scene/component data. UI, renderers, audio, script and network own their ECS public APIs directly; no separate adapter modules or compatibility namespaces. AssetServer is a shared service, ECS references resources through typed generational handles. Low-level device and transport services remain explicit resources; runtime integration milestones are tracked in ROADMAP.md. ECS supports transitive [required components](docs/ecs.md#required-components), used by retained UI. [Schedule](docs/schedule.md) drives fixed/update/render systems from the main loop. [Scene and render ECS](docs/scene.md) provide shared transforms and component-driven 2D/3D drawing. [ECS runtime](docs/runtime.md) connects scripts, spatial audio and replication to the same entities; `examples/runtime` verifies the complete path.

## Modules

Each directory in `modules/` is an independently configurable CMake project with its own public headers, implementation and tests. The aggregate target `veingine::veingine` only composes modules. Each C++ API uses its own `veingine::<module>` namespace and responsibility-specific headers under `veingine/<module>/`. There is no flat namespace or monolithic public header; include only what the caller needs. For example:

```cpp
#include <veingine/ecs/world.hpp>
#include <veingine/ecs/entity.hpp>
#include <veingine/ecs/query.hpp>
#include <veingine/jobs/dispatch.hpp>
// veingine::ecs::ecs_create(...), veingine::jobs::job_parallel_for(...)
```

A test-enabled aggregate build checks the actual acyclic CMake module graph and reachable public includes, then compiles each header in its own otherwise empty translation unit using the owning module's dependencies.

| Module / CMake target | Responsibility | Dependencies |
|---|---|---|
| loop / veingine::loop | fixed timestep, bounded catch-up, clock and frame pacing | POSIX clock |
| jobs / veingine::jobs | persistent bounded worker pool and range dispatch | POSIX threads |
| schedule / veingine::schedule | ECS fixed/update/render systems, access-aware task batches | ecs, loop, jobs |
| assets / veingine::assets | async typed resources, bounded arenas, cached handles, reload, rooted catalog, CPU mesh format/import and metadata | POSIX threads; Linux 5.6+ and procfs for disk |
| ecs / veingine::ecs | paged sparse sets, compact archetype SoA, arbitrary-length signatures, generational entities and queries | none |
| schema / veingine::schema | registered POD component descriptors, typed properties, external project schema parsing | ecs |
| ecsdb / veingine::ecsdb | canonical ECS composition, diagnostics, Lua, trusted native C ABI/shared-library host and optional managed .NET host ([docs](docs/ecsdb.md#managed-c-scripts)) | schema, algorithm, script |
| spatial / veingine::spatial | bounded XZ point index, stable exact radius queries and read-only job visitors | none |
| scene / veingine::scene | ECS local/global transforms and hierarchy | ecs |
| physics / veingine::physics (optional) | ECS fixed-step rigid bodies, actual collision queries, bounded 2D/3D contact and sensor pair lifecycle, 3D primitive sweeps, authored native 2D/3D CCD, point/fixed 3D and distance/revolute 2D constraints, AssetServer convex hulls/static triangle BVH, ECS-authored 3D compounds and real 2D convex polygons/multi-fixture bodies/edges, independent native 2D/3D backends and typed contracts | scene, assets, algorithm, optional Bullet and Box2D 2.4 |
| level / veingine::level | authored ECS level, stable entity IDs, component operations, history, portable level codec and scoped transform preview | scene, schema |
| ui / veingine::ui | ECS Node tree, layout, interaction and draw primitives, UTF-8/font atlas | ecs, FreeType, no GL |
| ui_gl / veingine::ui_gl | single-upload GL backend, clipped command batches | ui, graphics |
| platform / veingine::platform | SDL3 window and GL context | SDL3, OpenGL, GLEW |
| graphics / veingine::graphics | GLSL, GPU texture and render targets, buffer helpers/readback, native texture assets | OpenGL, GLEW, assets |
| renderer2d / veingine::renderer2d | ECS camera/sprite systems, batching, blend/clip | scene, graphics |
| renderer3d / veingine::renderer3d | ECS camera/mesh/light systems, instancing, visibility, GPU mesh finalization, bounds math/culling, material/shadows | scene, graphics |
| audio / veingine::audio | ECS sources/listeners, bounded mixer and device playback, PCM assets | scene, assets, SDL3 |
| script / veingine::script | ECS script instances, LuaJIT VM and protected calls, callback assets | schedule, assets, LuaJIT |
| net / veingine::net | ECS snapshots/codecs, nonblocking sockets and bounded transport | ecs, POSIX sockets |
| session / veingine::session | version handshake, peer lifecycle, routing, ECS snapshot transport | net |
| rpc / veingine::rpc | asynchronous bidirectional remote procedure calls, status and cancellation | session |

Public headers live in each module's `include/veingine/`. Native client code links only the module(s) it uses. No dependency from engine modules to game or example code.

## Build and tests

### Repeatable Linux development profiles

Use the checked-in CMake 3.25+ presets (Ninja). All build profiles use a
separate ignored directory under `out/presets/`, warnings-as-errors,
`compile_commands.json` for language tooling, TLS support, GPU tests OFF,
and one build job by default. Override jobs only on a safe development
machine; these presets are not a thermal monitor.

```sh
# Small headless engine iteration, no renderer, audio device, editor or game.
cmake --preset core
cmake --build --preset core
ctest --preset core -N
ctest --preset core

# Instrumented engine checks. Leak detection is enabled by the runtime by
# default; only disable it explicitly on a runner that cannot support LSan.
cmake --preset core-san
cmake --build --preset core-san
ctest --preset core-san -N
ctest --preset core-san

# Game/client tools: don't replace the existing standard build/ binary.
cmake --preset dev
cmake --build --preset veinbash
./out/presets/dev/examples/veinbash/veinbash_client

# Dedicated server target, without configuring render/audio projects.
cmake --preset server
cmake --build --preset server
./out/presets/server/examples/veinbash/server/veinbash_dedicated --assets examples/veinbash/assets --catalog session_catalog.lua --map reach_of_the_fallen --loopback-port 7777 --seat covenant
```

The `core` / `core-san` test presets select an explicit CPU regression
allowlist. Keep the list in sync when adding a test: inspect
`ctest --test-dir out/presets/core -N` and `ctest --preset core -N`
before running. GPU tests are intentionally not registered by these presets.
On the owner PC keep thermal monitoring active (stop our build at 84°C);
only run graphical tests with the owner's current supervision and 60 FPS cap.
The profiles target the currently supported Linux platform, not an unverified
Windows/macOS toolchain. The server preset shares the same authoritative
simulation target; for a minimal deployment-only configuration use the
independent `examples/veinbash/server` CMake project directly.

### Manual / independent module builds

```sh
cmake -S . -B /tmp/veingine-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=OFF
cmake --build /tmp/veingine-build -j2
ctest --test-dir /tmp/veingine-build --output-on-failure

# Independently configure one project (only its dependencies are built)
cmake -S modules/renderer2d -B /tmp/vein-2d -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-2d -j2
ctest --test-dir /tmp/vein-2d --output-on-failure
```

Keep GPU tests OFF for ordinary builds and CPU-only tests, including reused CMake caches. Enable them explicitly only in a dedicated rendering-QA build with a display/GL context. On the owner PC, do not run unattended GPU tests; observe thermal limits and keep builds at 1–2 jobs. A headless network/script/audio-test aggregate build can disable rendering with `-DVEINGINE_RENDER=OFF`; audio can be disabled with `-DVEINGINE_AUDIO=OFF`.
Current tested platform: Arch Linux x86_64, SDL3, OpenGL 3.3, GLEW, LuaJIT.

- [Loop](docs/loop.md): fixed step, interpolation, pacing and clock injection.
- [Jobs](docs/jobs.md): bounded worker pool, independent ranges, serial/parallel policy.
- [AssetServer](docs/assets.md): custom typed loader registration, async I/O and owner finalize, ECS AssetHandle, reload and measured memory/performance. Run `build/examples/assets/veingine_assets_demo`.
- [ECS](docs/ecs.md): generational entities, hybrid storage, bulk spawn and batch queries.
- [Physics 3D](docs/physics.md) / [Physics 2D](docs/physics2d.md): independently selectable Bullet and Box2D 2.4 backends, ECS-owned physical state, fixed-step synchronization, CPU presets and runnable examples.
- [Spatial](docs/spatial.md): bounded point snapshot and local radius queries.
- [Schema](docs/schema.md): typed project descriptors; [Level](modules/level/include/veingine/level/document.hpp): reusable ECS-authored level model, codec and history, no dependency on the editor.
- [ECS UI](docs/ui_tree.md): Bevy-inspired typed components and retained tree. Run `build/examples/ui/veingine_ui_demo`.
- [UI](docs/ui.md): low-level drawing primitives and GL backend. Diagnostic `build/examples/ui_primitives/veingine_ui_primitives_demo`.
- [Audio](docs/audio.md): offline PCM/WAV, spatial mixer, device API, benchmark/example.
- [Network](docs/net.md): TCP/UDP, framing, sessions, routing, latency and two-client example.
- [RPC](docs/rpc.md): asynchronous procedures, caller-defined method IDs, payloads, bounded calls and error handling.
- [Script](docs/script.md): restricted default and explicit trusted LuaJIT, native modules and callback handles.

Veingine is the only active project. Small test applications live in `examples/<name>/`, with independent CMake projects linked only against the required engine module. See [ROADMAP.md](ROADMAP.md) and [PROGRESS.md](PROGRESS.md). The unregistered local `examples/dark_fantasy_rts/` draft (if present) is not part of the active source tree; preserve authored files. Current RTS development is in `examples/veinbash/`. Historical build outputs are not source projects.

### 3D sample

```sh
/tmp/veingine-build/examples/renderer3d/veingine_scene3d --instances 1024 --frames 120 --size 512 --capture /tmp/scene.bmp
```

The sample uses a native perspective camera, indexed textured meshes, a directional material and GPU instancing. It renders to an actual framebuffer and validates non-clear pixels. Timing is submit + GPU completion, **not application FPS**. See repository PROGRESS.md for measured workloads.

See [validation and scope limits](docs/validation.md) for reproducible independent
builds, sanitizer procedures and measured workloads.

### 2D sample

```sh
/tmp/veingine-build/examples/renderer2d/veingine_scene2d --sprites 10000 --frames 120 --size 512
/tmp/veingine-build/examples/renderer2d/veingine_scene2d --instanced --sprites 10000 --frames 120 --size 512
```

The compact instance path uses 56 bytes per sprite (vs 192 expanded vertex bytes);
one draw for an atlas batch. The general expanded batch remains available for
arbitrary vertices/clipping and custom shaders.


## Scene editor

A standalone, ECS-first level editor lives in [editor/](editor/README.md).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=OFF
cmake --build build -j2
./build/editor/veingine_editor --demo
```

Create entities and children, add/remove arbitrary registered ECS component schemas, edit typed properties, duplicate, inspect the asset catalog and use live Move/Rotate/Scale gizmos. External `--schema FILE` defines project components without rebuilding; `.mesh` and triangulated `.obj` geometry load asynchronously. Generic schema-keyed V2 levels and bounded undo/redo retain authored data. See [editor scope and controls](editor/README.md) and [schema format](docs/schema.md). The editor is a UI client of `veingine::schema`, `veingine::level`, `veingine::assets` and `veingine::renderer3d`; level editing, serialization, asset catalog and CPU import are engine APIs, available without the editor.

## Independent example projects

```sh
cmake -S examples/rpc -B /tmp/vein-rpc-example -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-rpc-example -j2
ctest --test-dir /tmp/vein-rpc-example --output-on-failure
```

Set `-DVEINGINE_EXAMPLES=OFF` for the production engine-only build.
No example code is linked into engine modules or the aggregate library.

## Правила разработки

Обязательный стандарт: [CODING_RULES.md](CODING_RULES.md). Операционные инструкции — [AGENTS.md](AGENTS.md).
