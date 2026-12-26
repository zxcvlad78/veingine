# Architecture

Veingine is a library, not the game. The sole architectural standard is
[CODING_RULES.md](../CODING_RULES.md).

## Ownership and update order

| Owner | Owns | Does not own |
|---|---|---|
| ECS world | Entity lifetime, component membership and values | Resource bytes, native device objects, gameplay policy |
| Schema / ECSDB | Reflected component definition, validation, canonical composition/codec | Parallel authority, game categories, network authorization |
| AssetServer | Typed resource loading, decode, revision, lifetime/lease | Render/UI/game decisions |
| Schedule / loop / jobs | Phases, fixed timing, access-aware dispatch | Game rules or native device policy |
| Scene / animation | Transform hierarchy, pose/playback data | Game command authority |
| Physics | Explicit native solver world and ECS synchronization | Another uncontrolled simulation of the same body |
| Renderer / audio / UI | Presentation using authoritative or derived ECS data | Authoritative game mutation |
| Net / session / RPC | Transport, protocol and typed payload validation | Account/game permission policy |
| Application | Authored game data, commands and authoritative simulation | Duplicated low-level engine services |

A typical frame pumps completed assets on the owner thread, runs fixed simulation
systems (with explicit declared accesses), updates hierarchy and animation,
then extracts presentation and submits draws/audio. This describes order and
ownership, not a mandatory application-global object. Use
[Schedule](schedule.md), [runtime](runtime.md) and [scene](scene.md) for concrete
contracts. A dedicated server omits presentation entirely.

### Composition and native access

Register independent POD components once. Dense archetype columns serve hot
iteration; sparse sets support rarer composition. Generational handles are
world-local, and required components express shared infrastructure, not
hardcoded actor types. Structural mutations invalidate borrowed views. Native
ECSDB query visitors use an exclusive read phase, not a writable scheduler
barrier. See [ECS](ecs.md).

Register schema/default/validator once in the owning module. ECSDB creates
validated drafts, resolves stable keys and emits canonical data, not raw native
padding, pointers or local entity/asset handles. Runtime Lua editing and read
queries remain independently gated; native C/C++ and C# are explicitly trusted
same-process code, not a sandbox. See [ECSDB](ecsdb.md) and [script](script.md).

### Data and identity boundaries

Resolve portable stable identifiers against the destination world/AssetServer.
Keep asset leases across usage; publish/reload at safe phase boundaries.
Native backend handles and borrowed column pointers cannot cross serialization.
Network payload validation is separate from authentication/authorization.
Veinbash's MatchRuntime owns permission checks and game-state changes;
clients submit commands, not arbitrary ECS property writes.

## Module dependencies

All 25 independent targets use `veingine::<name>`. Direct engine dependencies
below follow their CMake declarations (including private link dependencies);
external dependencies are described in [build](build.md).

| Module | Direct engine dependencies |
|---|---|
| algorithm, assets, ecs, jobs, loop, spatial, platform | none |
| schema | ecs, assets |
| animation | assets, ecs, schema |
| schedule | ecs, jobs, loop |
| scene | ecs, schema |
| level | scene, schema, assets |
| physics | scene, assets, algorithm |
| script | schedule, assets, algorithm |
| ecsdb | schema, script, algorithm |
| console | schema, script |
| net | ecs, schema, algorithm |
| session | net |
| rpc | session, schema |
| ui | ecs |
| graphics | assets |
| renderer2d, renderer3d | graphics, scene, animation, algorithm |
| audio | scene, assets |
| ui_gl | ui, graphics |

Root CMake composes targets; it checks the real dependency graph and compiles
public headers independently. Engine modules never depend on game/example/editor
code. See the [complete module index](README.md) for public headers and tests.

## Performance and limits

Bound capacities, allocate scratch once, avoid per-entity allocations and
profile actual work. Synthetic ECS, isolated rigid bodies and software GL
are different workloads, not a full-game FPS guarantee. See [validation](validation.md).
