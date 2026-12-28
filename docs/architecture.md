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

All 28 independent targets use `veingine::<name>`. Direct engine dependencies
below follow their CMake declarations (including private link dependencies);
external dependencies are described in [build](build.md).

| Module | Direct engine dependencies |
|---|---|
| memory, threading, loop, spatial, platform | none |
| algorithm, jobs | threading |
| assets | threading, algorithm |
| ecs | memory, algorithm |
| schema | ecs, assets, memory, algorithm |
| animation | assets, ecs, schema |
| schedule | ecs, jobs, loop |
| scene | ecs, schema, algorithm |
| particles | scene, ecs, schema, algorithm |
| level | scene, schema, assets, memory, algorithm |
| physics | scene, assets, algorithm, threading (Jolt) |
| script | schedule, assets, algorithm, threading |
| ecsdb | schema, script, algorithm, memory, threading |
| console | schema, script, memory |
| net | ecs, schema, algorithm, memory, threading |
| session | net, algorithm |
| rpc | session, schema, memory |
| ui | ecs, algorithm |
| graphics | assets |
| renderer2d | graphics, scene, animation, algorithm |
| renderer3d | graphics, scene, animation, schema, particles, algorithm |
| audio | scene, assets, algorithm |
| ui_gl | ui, graphics |

Root CMake composes targets; it checks the real dependency graph and compiles
public headers independently. Engine modules never depend on game/example/editor
code. See the [complete module index](README.md) for public headers and tests.

## Deterministic integer mixing and lexical ordering

`algorithm/mix64.hpp` defines the exact stateless SplitMix64 output
permutation with unsigned modulo-2^64 arithmetic. The caller still owns
its input encoding, accumulator, RNG state advance and index reduction.
This is not a cryptographic primitive or an authentication mechanism.
ECS, scene, assets, UI, physics and Veinbash each keep their existing key
construction, generation checks, weather/appearance and sampling rules.
One native/SDK independent million-value digest validates the exact
permutation. AssetCatalog uses the existing common heapsort with bytewise
strcmp; no file format or lexical policy change.

## Unicode scalar decoding

`algorithm/utf8.hpp` is the single bounded, allocation-free scalar decoder.
Width zero denotes invalid input or an empty span; a literal U+0000 has
width one. It rejects overlong forms, surrogate encodings and values above
U+10FFFF. No text-specific policy is embedded in the decoder. Asset catalog
and pack paths share a lexical path validator (backslash and embedded NUL
rejected; pack has its own existing ASCII-control rule). Schema text keeps its
C0/C1 exclusion. UI consumes exactly one byte for an invalid sequence,
returns the replacement scalar, and preserves its EOF contract. No change to
serialized formats, grapheme segmentation, shaping or IME support. The
AssetServer lexical operations no longer live in the Linux file I/O unit;
this alone is not a native filesystem port.

## Aligned native buffers

The leaf header-only `veingine::memory` module provides one matched
`allocate_aligned(bytes, alignment)` / `free_aligned(pointer)` pair for
native component columns, required defaults, typed decode/edit scratch,
and other explicitly aligned storage. Valid small power-of-two alignments
are promoted to pointer alignment; zero-sized, invalid and unrepresentable
requests return null before calling the native allocator. Sizes do not need
alignment rounding, and no engine-side metadata or extra allocation is
introduced. Null release is a no-op. Use ordinary malloc/free for ordinary
byte storage; do not mix the two pairs. AssetServer's arena remains its own
allocation/lifetime domain.

POSIX uses `posix_memalign` / `free`; Windows selects
[`_aligned_malloc`](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/aligned-malloc)
and [`_aligned_free`](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/aligned-free),
which must be matched. Linux allocation, injected failure and real module
lifetimes are tested. Native Windows/macOS execution remains unverified.

## Performance and limits

Bound capacities, allocate scratch once, avoid per-entity allocations and
profile actual work. Synthetic ECS, isolated rigid bodies and software GL
are different workloads, not a full-game FPS guarantee. See [validation](validation.md).
