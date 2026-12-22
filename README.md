# Veingine

Standalone procedural C++20 game-engine library. No game-specific IDs, assets, STL containers or object hierarchy.

## ECS-first architecture

The engine runtime uses one ECS world for scene/component data. Low-level device and transport services remain explicit resources; runtime integration milestones are tracked in ROADMAP.md. ECS supports transitive [required components](docs/ecs.md#required-components), used by retained UI. [Schedule](docs/schedule.md) drives fixed/update/render systems from the main loop. [Scene and render ECS](docs/scene.md) provide shared transforms and component-driven 2D/3D drawing. [ECS runtime](docs/runtime.md) connects scripts, spatial audio and replication to the same entities; `examples/runtime` verifies the complete path.

## Modules

Each directory in `modules/` is an independently configurable CMake project with its own public headers, implementation and tests. The aggregate target `veingine::veingine` only composes modules. Each C++ API uses its own `veingine::<module>` namespace and responsibility-specific headers under `veingine/<module>/`. There is no flat namespace or monolithic public header; include only what the caller needs. For example:

```cpp
#include <veingine/ecs/world.hpp>
#include <veingine/ecs/entity.hpp>
#include <veingine/ecs/query.hpp>
#include <veingine/jobs/dispatch.hpp>
// veingine::ecs::ecs_create(...), veingine::jobs::job_parallel_for(...)
```

A test-enabled aggregate build compiles each header in its own otherwise empty translation unit using the owning module's dependencies.

| Module / CMake target | Responsibility | Dependencies |
|---|---|---|
| loop / veingine::loop | fixed timestep, bounded catch-up, clock and frame pacing | POSIX clock |
| jobs / veingine::jobs | persistent bounded worker pool and range dispatch | POSIX threads |
| schedule / veingine::schedule | ECS fixed/update/render systems, access-aware task batches | ecs, loop, jobs |
| ecs / veingine::ecs | paged sparse sets, compact archetype SoA, arbitrary-length signatures, generational entities and queries | none |
| scene / veingine::scene | ECS local/global transforms and hierarchy | ecs |
| render_ecs / veingine::render_ecs | ECS camera, sprite, mesh and light extraction, culling and batches | scene, renderer2d, renderer3d |
| ui / veingine::ui | bounded immediate-mode UI, layout, UTF-8 input, font atlas and draw commands | FreeType, no GL |
| ui_ecs / veingine::ui_ecs | retained ECS UI, typed Node and visual components, flex/grid, input | ui, ecs |
| ui_gl / veingine::ui_gl | single-upload GL backend, clipped command batches | ui, graphics |
| platform / veingine::platform | SDL3 window and GL context | SDL3, OpenGL, GLEW |
| graphics / veingine::graphics | GLSL, GPU texture and render targets, buffer helpers/readback | OpenGL, GLEW |
| renderer2d / veingine::renderer2d | sprite layout, camera, batching, blend/clip | graphics |
| renderer3d / veingine::renderer3d | mesh/UV, instancing, visibility, directional material/shadows | graphics |
| audio_ecs / veingine::audio_ecs | ECS audio source/listener lifecycle and transforms | scene, audio |
| script_ecs / veingine::script_ecs | ordered protected LuaJIT entity callbacks | schedule, script |
| net_ecs / veingine::net_ecs | explicit codec-based ECS snapshots over sessions | ecs, session |
| audio / veingine::audio | bounded audio mixer, spatial sources and device playback | SDL3 |
| script / veingine::script | LuaJIT VM, protected calls and references | LuaJIT |
| net / veingine::net | nonblocking socket and bounded frame transport | POSIX sockets |
| session / veingine::session | version handshake, peer lifecycle, routing and controls | net |
| rpc / veingine::rpc | asynchronous bidirectional remote procedure calls, status and cancellation | session |

Public headers live in each module's `include/veingine/`. Native client code links only the module(s) it uses. No dependency from engine modules to game or example code.

## Build and tests

```sh
cmake -S . -B /tmp/veingine-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/veingine-build -j4
ctest --test-dir /tmp/veingine-build --output-on-failure

# Independently configure one project (only its dependencies are built)
cmake -S modules/renderer2d -B /tmp/vein-2d -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-2d -j2
ctest --test-dir /tmp/vein-2d --output-on-failure
```

GPU tests need a display/GL context. A headless network/script/audio-test aggregate build can disable rendering with `-DVEINGINE_RENDER=OFF`; audio can be disabled with `-DVEINGINE_AUDIO=OFF`.
Current tested platform: Arch Linux x86_64, SDL3, OpenGL 3.3, GLEW, LuaJIT.

- [Loop](docs/loop.md): fixed step, interpolation, pacing and clock injection.
- [Jobs](docs/jobs.md): bounded worker pool, independent ranges, serial/parallel policy.
- [ECS](docs/ecs.md): generational entities, hybrid storage, bulk spawn and batch queries.
- [ECS UI](docs/ui_ecs.md): Bevy-inspired typed components and retained tree. Run `build/examples/ui_ecs/veingine_ui_ecs_demo`.
- [UI](docs/ui.md): renderer-independent widgets/interaction/layout, font atlas and GL backend. Run `build/examples/ui/veingine_ui_demo`.
- [Audio](docs/audio.md): offline PCM/WAV, spatial mixer, device API, benchmark/example.
- [Network](docs/net.md): TCP/UDP, framing, sessions, routing, latency and two-client example.
- [RPC](docs/rpc.md): asynchronous procedures, caller-defined method IDs, payloads, bounded calls and error handling.
- [Script](docs/script.md): restricted default and explicit trusted LuaJIT, native modules and callback handles.

Veingine is the only active project. Small test applications live in `examples/<name>/`, with independent CMake projects linked only against the required engine module. See [ROADMAP.md](ROADMAP.md) and [PROGRESS.md](PROGRESS.md). Previous RTS work is retained in the Git history, not in the active source tree.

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


## Independent example projects

```sh
cmake -S examples/rpc -B /tmp/vein-rpc-example -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-rpc-example -j2
ctest --test-dir /tmp/vein-rpc-example --output-on-failure
```

Set `-DVEINGINE_EXAMPLES=OFF` for the production engine-only build.
No example code is linked into engine modules or the aggregate library.
