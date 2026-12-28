# Documentation

Start with [build and test](build.md), then [architecture](architecture.md).
The module's public headers and executable tests are the API authority; guides
describe integration, ownership and current limits. Historical evidence is
available through [history](history.md), not mixed into the active roadmap.

## Module reference

| Module / target | Responsibility | Start here |
|---|---|---|
| `memory` | Matched native aligned allocation/free | [Contract](architecture.md#aligned-native-buffers), [headers](../modules/memory/include/veingine/memory) |
| `algorithm` | Allocation-free sorting, grouping, identities, UTF-8 scalar decoding | [Headers](../modules/algorithm/include/veingine/algorithm), [tests](../modules/algorithm/tests) |
| `ecs` | Dense archetypes, sparse sets, required components, read phases | [Guide](ecs.md), [example](../examples/ecs) |
| `schema` | Typed reflection, registration, validation, canonical fields | [Guide](schema.md) |
| `ecsdb` | Composition, diagnostics, canonical serialization, language adapters | [Guide](ecsdb.md), [native example](../examples/native_script) |
| `loop` | Fixed/update/render clocks, pacing and bounded catch-up | [Guide](loop.md) |
| `threading` | Native thread ownership, identity, exclusive locks and condition variables | [Guide](threading.md) |
| `jobs` | Bounded worker pool, range dispatch | [Guide](jobs.md), [example](../examples/loop_jobs) |
| `schedule` | Access-aware ECS system phases | [Guide](schedule.md) |
| `spatial` | Spatial indexing and bounded queries | [Guide](spatial.md) |
| `assets` | Typed asynchronous resources, leases and pack catalog | [Guide](assets.md), [pack format](../modules/assets/PACK_FORMAT.md) |
| `scene` | Transform hierarchy and visibility | [Guide](scene.md) |
| `particles` | Authored ECS emitters and bounded fixed-tick presentation particles | [Guide](particles.md), [tests](../modules/particles/tests) |
| `animation` | Atlas/skeleton assets and playback | [Atlas](scene.md#variable-duration-atlas-animation-optional-renderer2d-binding), [rig](scene.md#portable-skeletal-animation-and-native-skin-projection) |
| `physics` | Generic solver contracts, optional Bullet/Jolt and Box2D | [3D](physics.md), [Jolt](physics-jolt.md), [2D](physics2d.md) |
| `level` | Stable authored entity IDs, transactional scene editing/history | [Guide](level.md), [example](../examples/level), [editor](../editor/README.md) |
| `platform` | SDL3 window and GL context | [Header](../modules/platform/include/veingine/platform/window.hpp) |
| `graphics` | GL textures, buffers, shaders and targets | [Headers](../modules/graphics/include/veingine/graphics) |
| `renderer2d` | ECS sprite batching and painter order | [Guide](scene.md), [example](../examples/renderer2d) |
| `renderer3d` | ECS mesh/material/shadow/skin/particle rendering | [Guide](scene.md), [example](../examples/renderer3d) |
| `ui` | ECS retained UI, widgets, layout and text | [Guide](ui.md), [tree](ui_tree.md) |
| `ui_gl` | UI GL draw backend | [Header](../modules/ui_gl/include/veingine/ui_gl/renderer.hpp) |
| `audio` | PCM, spatial sources/listeners and mixer/device | [Guide](audio.md), [example](../examples/audio) |
| `script` | LuaJIT VM, protected calls, references and ECS callbacks | [Guide](script.md) |
| `console` | Commands, completion and Lua adapter | [Guide](../modules/console/README.md) |
| `net` | Socket/frame transport and schema replication | [Guide](net.md), [module](../modules/net/README.md) |
| `session` | Peer/handshake and session lifetime | [Guide](net.md#session-level), [example](../examples/session) |
| `rpc` | Bounded bidirectional raw/typed calls | [Guide](rpc.md) |

See [runtime integration](runtime.md) for a shared ECS example. [Module
dependencies](architecture.md#module-dependencies) describes how they fit together.

## Applications and tools

- [Veinbash](../examples/veinbash/README.md), [dedicated server](../examples/veinbash/server/README.md), [remote client](../examples/veinbash/remote/README.md)
- [Examples](../examples/README.md)
- [Veingine Viewer](../tools/viewer/README.md), [vngpck](../tools/vngpck/README.md), [path picker](../tools/path_picker/README.md)
- [Editor](../editor/README.md) (maintenance only until core stabilization)

## Development

[Current roadmap](../ROADMAP.md) · [Progress](../PROGRESS.md) ·
[Validation](validation.md) · [Coding rules](../CODING_RULES.md) ·
[Audit and history](history.md).
