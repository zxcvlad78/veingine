# AssetServer

Independent, headless CMake module `modules/assets`, target
`veingine::assets`, namespace `veingine::assets`. Uses the shared native threading module; Linux 5.6+ and procfs for confined disk I/O.
Typed resources are shared service data; ECS entities hold handles, never own a
second scene registry. No extension list or hardcoded content. Every type is
registered with its own decode/finalize/destroy functions.

## Contents

- [Request, lookup and lifetime](#request-lookup-and-lifetime)
- [Optional disk source watches (V298)](#optional-disk-source-watches-v298)
- [Threading and memory](#threading-and-memory)
  - [Compact native arena blocks](#compact-native-arena-blocks)
  - [Compact resident metadata](#compact-resident-metadata)
- [Custom types](#custom-types)
- [Mesh and file catalog](#mesh-and-file-catalog)
- [Native file metadata comparisons](#native-file-metadata-comparisons)
- [Exact native descriptor transfers](#exact-native-descriptor-transfers)
- [Atomic chosen-path writer (V266)](#atomic-chosen-path-writer-v266)
- [Build and verification](#build-and-verification)
  - [Raw-byte sources](#raw-byte-sources)
  - [Typed shader sources](#typed-shader-sources)
- [Portable typed asset references](#portable-typed-asset-references)
  - [Resolve directly from reflected ECS storage](#resolve-directly-from-reflected-ecs-storage)
  - [Explicit texture / atlas sources](#explicit-texture--atlas-sources)
  - [One skeletal source, separate native views](#one-skeletal-source-separate-native-views)
  - [Portable authored PBR materials (VMAT)](#portable-authored-pbr-materials-vmat)
  - [Bounded ready-resource read passes](#bounded-ready-resource-read-passes)

## Request, lookup and lifetime

- Create AssetServer using explicit maximum entries, types, outstanding work,
  worker count, normalized path capacity, source size, CPU payload budget,
  arena block growth target, optional initial reserve, optional disk watch
  capacity (`max_watches`), and optional root directory. Null root means memory-only.
- Register a loader via asset_register (type IDs include server identity).
  asset_request(type, path, variant) uses disk; asset_request_memory copies the
  caller bytes for asynchronous decode. Deduplicate by (type, normalized key,
  variant, disk/memory). A duplicate request retains the existing handle,
  does not parse/copy/load another resource. Different variants are independent.
  A mounted immutable pack resolves each distinct known file key once and
  borrows its canonical TOC entry through decode/reload; it does not allocate
  another key string. Missing file keys retain asynchronous IO failure and
  an owned normalized key until release. Disk and memory requests still own
  their normalized keys, including memory requests on a mounted server.
  Linux file loading uses openat2 with RESOLVE_BENEATH and RESOLVE_NO_SYMLINKS
  (Linux 5.6+), O_PATH regular-file verification and a pinned descriptor reopen
  via procfs; unavailable protection fails closed. Slash and dot paths normalize;
  traversal above root, absolute paths and
  symlink/FIFO sources are rejected. This is rooted local file access, not
  an OS sandbox for arbitrary native loaders.
- AssetHandle is 16 bytes: owner, slot, generation. asset_get(server, handle,
  expected_type) is a direct, allocation-free, lock-free lookup, rejects stale,
  released, foreign and wrong-type handles. Template TypedAssetHandle<T> is a
  convenience pairing with the caller-registered dynamic type ID. Native
  builtin consumers check a stable explicit AssetLoader.type_tag via
  asset_type_matches before accepting a dynamic ID; an arbitrary untagged
  custom payload cannot be cast to a builtin resource. Compatible custom
  loaders may explicitly opt into the matching builtin token, promising its
  resident layout and lifetime contract. `asset_type_matches_context` additionally
  compares the registered loader user pointer when a consumer requires the
  exact owner context (for example a callback pinned to one Lua VM).
- Each successful request/retain owns one ref. Explicitly release once.
  POD copies in ECS components are borrowed handles, **not** implicit refcount
  operations; application/asset catalog retains while used, releases after
  last use. Access no raw payload pointer across asset_pump/release/reload;
  resolve at point of use. An absent/loading/stale handle is not a fabricated
  fallback: render counts unavailable, audio waits/rejects, script skips.
- Immutable dependency leases: `asset_pin_ready` validates the exact dynamic
  type; `asset_pin_ready_many` accepts a disjoint caller-owned handle array,
  one common native type tag and caller-owned `AssetPinned` result rows
  (24 bytes on 64-bit). Compatible registered loaders can share the tag.
  Each occurrence owns one pin, including duplicates. Acquisition is atomic:
  pending/reloading, failed, stale, wrong-tag or reference-limit entries
  roll back tentative counters, leave the result array unchanged, and do
  not invoke any destructor or change revision. No allocation, no extra
  per-slot metadata, and only one owner admission per group. The payload
  and nested storage remain immutable until the matching unpin, even
  across unrelated publications. Ordinary release cannot consume a pin.
  Use exact typed single pinning after context checks for backend-specific
  payloads. `asset_unpin_many` releases in reverse acquisition order and
  consumes all valid pins, returning the first error; BUSY from a foreign
  or reentrant caller leaves the group intact. Do not retry an admitted
  group after an error. Caller arrays must remain live throughout both
  calls, and all consumers must be destroyed before releasing leases.
  Explicit groups are not an automatic dependency graph/hot-reload policy.
- Last release retires ready work immediately or cancels pending publication.
  Queued work can be skipped; a deduplicated request can revive a still-live
  pending key (new generation, original copied input). The released handle
  stays stale. Running native decode
  is cooperative; no forced thread cancellation. On reuse, generation changes;
  generation wrap retires the slot. No cross-server reuse.
- asset_reload / asset_reload_memory use the same handle. Old READY value and
  revision remain readable throughout staging, replaced only on successful
  owner pump. Failure leaves old resident and error/status in AssetInfo.
  Optional host-driven disk source polling is described below. Last release
  reclaims CPU storage and invokes registered external resource destructor.

## Optional disk source watches (V298)

Include `veingine/assets/watch.hpp`. Set `AssetConfig.max_watches` to the
explicit number of disk handles the host intends to watch, at most
`max_assets`; zero allocates no watch arrays. A rooted disk server only,
not caller-memory or mounted packages. For an existing request:

```cpp
// Owner thread, before the first successful pump if possible.
if (asset_watch(server, handle) == ASSET_OK) {
    // On the host's chosen hot-reload cadence, not every render frame:
    asset_watch_poll(server, checks_per_tick);
}
// At the normal owner publication boundary:
asset_pump(server, max_results);
```

A successful publication is the source baseline, not a separately opened
metadata guess. If the watch is attached after publication, its first
admitted check fully reloads once: this avoids mistaking a changed file's
current metadata for the bytes of an older resident. Adding a watch while
the initial load is pending requires no duplicate decode. `asset_unwatch`
is idempotent and stops new scheduled work, without canceling a job already
admitted. The watch does not own another reference; final release removes it
immediately, also if a pending key can subsequently be revived with a new
generation. Quiesce stops scheduling and drains workers using the normal
terminal contract. `asset_watch_stats` reports the number of registered
watches, cumulative admitted checks and completed unchanged checks.

Each poll inspects at most the host's requested number of distinct rows,
round-robin, and queues only available work through the existing worker
pool. The return is jobs queued, not files changed. Pinned, in-flight,
and exhausted revisions are skipped; a pin is never silently revoked.
Dependency consumers that hold immutable pins still need an explicit release
and rebind policy. `AssetInfo` retains normal readiness/revision and error
semantics. Existing `asset_reload` is always forceful, even if metadata
matches; after a successful explicit reload the watch baseline is updated.
IO, decode and finalize failures preserve the old ready resident and are
retried on a subsequent admitted check. A successful publication with a
prior destroy-callback diagnostic is still a valid published source; an
unchanged check retains that diagnostic rather than repeating destruction.

Workers reuse the existing root-confined regular-file path and descriptor
observation. Exact native identity, size, modified time and change time
match means no source payload read, decode, finalize, destructor or
publication. Metadata equality is not a content hash; changes after an
observation are visible on later checks. Pack and memory reload behavior
is unchanged. There is no filesystem-event backend, global file scan,
automatic dependency graph or cross-platform native watch claim.

Dense watch rows, an occupancy-bounded integer index sized for watch
capacity and optional pending-job observations are reserved once. No added
`Slot`, `Metadata` or `Work` bytes; opt-in allocation is included in
`AssetStats.metadata_bytes`. At 100k configured slots with 8 watch rows
and 16 pending jobs, it adds 1,848 B; opt-out adds only 16 B per server for
the appended configuration/pointer relative to V297. Recompile C++
consumers using the new `AssetConfig` layout. See [validation](validation.md#v298-bounded-disk-source-watch-28-december-2026).

## Threading and memory

Dedicated bounded persistent I/O/decode workers; they never create GL objects,
touch Lua VM/mixer or mutate ECS. Queue mutex covers only push/pop, not
read/decode. The owner calls asset_pump(server, max_results) at a safe frame
boundary, typically an exclusive Update system, before consumers. This
bounds publication count, not the duration of a custom finalize (GPU upload or
Lua compile must fit caller budget). No wait for I/O in render loop.
Read-only parallel asset_get/info are allowed while owner is not mutating
and handles are retained. Loader settings/user data outlive server, immutable
or thread-safe when accessed by workers. Finalizers and destructors are
nonreentrant owner-thread callbacks. Destroy server after users and before
GPU context, Lua VM, mixer or loader context; shutdown joins active workers. AssetServer now uses the shared native [threading](threading.md) module
for owner identity, native worker handles, mutex and condition variable;
root-confined file I/O and data semantics remain unchanged and Linux-specific.

Decode uses a monotonic AssetArena, copies retained bytes from borrowed input.
Failed decode scratch is released by its worker immediately, rather than held
until the next owner pump.
Optional finalize builds a separate resident in another arena; decoded
staging reclaimed immediately, resident stable until reload/release.
Without finalize the decode arena becomes resident. Use asset_allocate for
aligned custom payload allocation; output must be arena-owned.
Failed finalize must clean up external resources or return a valid resident
object for destroy. The same contract applies if a native C++ callback throws.
A decoder exception becomes `ASSET_CALLBACK_EXCEPTION` with
`AssetError.detail=ASSET_CALLBACK_DECODE`: worker-owned staging and source
bytes are reclaimed before the completion is pumped. A finalizer exception
is `ASSET_CALLBACK_FINALIZE`; an initialized arena-owned cleanup object in
the output is passed to the registered destructor exactly once. Failed
first load is FAILED; failed reload preserves the previous READY value and
revision. The owner callback guard and bounded work slot are always restored
after a caught C++ exception.

If a destroy callback throws, engine-owned storage is still reclaimed,
`AssetStats.destroy_exceptions` increments and the callback is not retried:
it may already have released some native resources. A successful reload
publishes the new value and revision even when old-object cleanup throws;
`AssetInfo.error` reports `ASSET_CALLBACK_EXCEPTION` /
`ASSET_CALLBACK_DESTROY`. If cleanup of an already failed finalization also
throws, its original finalizer error is preserved and the separate counter
records the cleanup failure. A successful final reference release consumes
the handle regardless of destructor exception; inspect the counter for
cleanup diagnostics instead of retrying a stale release.
`asset_server_destroy` returns `ASSET_CALLBACK_EXCEPTION` if a destructor
threw during completed teardown (pointer is no longer valid); ASSET_BUSY /
ASSET_INVALID perform no teardown. In particular any immutable pin blocks
ordinary destroy, before worker shutdown or payload release. The owner-local
count of pinned slots changes only at first/last pin, including batch
rollback; ordinary retained references do not prevent final owner teardown.

If a startup decoder may still borrow an immutable dependency, first call
`asset_server_quiesce` on the owner. It terminally stops and joins every
worker, without publishing pending work or invalidating live residents.
It immediately reclaims pending staging and retires already-released
entries; a canceled first load is FAILED, a canceled reload retains the
old READY value/revision, both report appended ASSET_CANCELLED. No
deferred work ownership prevents normal release of a dependent resident.
New requests/register/retain/pin/reload are BUSY and pump returns zero;
existing reads, release and unpin remain available. Quiesce is idempotent
and not a reusable pause. Then
destroy dependent consumers, release their pins, and call
`asset_server_destroy` normally. Destroy joins if not already stopped and
attempts remaining resident destructors even after one throws.
Existing normal destroy callers can ignore ASSET_OK. If a valid initialized synchronization
operation or worker join unexpectedly fails after shutdown has begun, the
shared native invariant handler diagnoses the error and fails-stop before
any worker-visible allocation or resident destructor is released. This
includes failed create rollback, which has no public owning server handle
to retry. ASSET_BUSY/INVALID semantics and callback exception consumption
remain unchanged. This is different from ordinary acquisition failures:
allocation, mutex/condition initialization and worker startup failures
still unwind resource ownership and permit a normal retry.

These are containment rules for ordinary C++ exceptions that propagate to
the callback boundary, not noexcept termination, signals, abort, nonlocal
jumps, a native code sandbox or guarantee of external resource cleanup. Callbacks remain
responsible for their external resources, may not use nonlocal jumps or
terminate/cancel threads, and must not corrupt memory or reenter mutations.
Explicit max_payload_bytes budgets CPU input buffers,
owned keys, arena blocks and padding, with atomic bounds across workers.
Known packed keys are already accounted in the immutable pack metadata;
there is no duplicate payload allocation.
Each fresh arena starts from actual requested bytes and required alignment
padding when `arena_initial_block_bytes=0` (default). Repeated allocations
grow the next block geometrically, capped by `arena_block_bytes` unless one
allocation itself requires more. Live block addresses never move; the
existing exact-demand fallback still works under the global budget.
A nonzero initial reserve up to the configured target is available for
loaders/workloads with known many small allocations; setting it equal to
`arena_block_bytes` preserves eager allocation behavior. This trades more
resident slack for fewer allocations in some nested-resource workloads.
Metadata
arrays fixed at creation; measured separately. External GPU/VM/audio
allocations are owned and budgeted by respective services, not counted
as CPU asset arena bytes. No object constructors/destructors are implicit:
backend ownership is the registered destructor contract.

## Custom types

The independent examples/assets demo implements a custom variable-length
Curve resource and ordinary ECS component containing an AssetHandle. It
registers only its decode callback, no engine registration code changes:

```cpp
// Custom format and allocator chosen by application:
veingine::assets::AssetTypeId curve_type{};
auto status = veingine::assets::asset_register(server, {curve_decode, nullptr, nullptr, nullptr}, &curve_type);
// Check status, then acquire with asset_request or asset_request_memory.
// Later after asset_pump:
auto *curve = veingine::assets::asset_get(server,
    veingine::assets::TypedAssetHandle<Curve>{component.curve, curve_type});
```

The example verifies custom arena-owned arrays and a hot reload without
rewriting ECS components. The same API serves the built-in resource loaders:

| Module | Loader | Decoded input | Resident payload |
|---|---|---|---|
| assets | texture_decode_native | LE u32 width/height + mask8 or RGBA8 bytes, explicit channels | Arena-owned `TextureData` |
| graphics | texture_asset_loader | CPU data decoded by assets; GPU finalization only | Texture GL resource |
| assets | mesh_source_loader | Native `.mesh` or triangulated `.obj`; CPU validation, all-frame local AABB | Arena-owned `MeshData` |
| renderer3d | mesh_asset_loader / mesh_file_asset_loader | CPU data decoded by `assets`; owner-only GPU finalization | Mesh3D GL resource |
| assets | pcm_decode_native / pcm_decode_wav | LE native PCM or strict mono/stereo WAV | Arena-owned `PcmData` |
| audio | pcm_asset_loader / wav_asset_loader | CPU PCM decoded by assets; mixer finalization only | mixer-owned AudioClipId |
| script | callback_asset_loader | Lua text chunk returning a function | VM-owned pinned ScriptRef |

R8 mask textures sample as white RGB with coverage alpha, by GL texture swizzle (no per-sprite shader branch). These loaders support file/memory source with documented native formats; no
claim of PNG/glTF importer coverage yet. Strict WAV import and native PCM encode/decode are CPU asset APIs; `audio::wav_asset_loader` publishes a mixer clip. Custom codecs can
register any data format. ECS Sprite2D/MeshRenderer/AudioSource/ScriptInstance
store AssetHandle and resolve using explicit expected resource type IDs in
their systems; no content pointers cached by entities. Mesh GL instance/frame
cache is owner-only backend mutation. Hot reload texture/PCM/script function
affects same entities; old resource persists on failure. Lua callback chunk
gets per-asset globals and inherits registered APIs; external native/library
side effects are not a transactional sandbox. Font atlas and UI draw tokens
remain explicit backend resources; migrating them to managed asset loaders is
a separate task.

## Mesh and file catalog

`assets/mesh.hpp` exposes backend-independent typed mesh data, native encoding,
and CPU-only native/file decoders. File decoding selects `.mesh` or `.obj`
without any renderer dependency. `assets/mesh_import.hpp` imports an OBJ with
triangulated faces directly into typed data; explicit native-format export is
separate. Invalid indices, mixed missing UVs, non-finite data and degenerate
triangles reject the load; OBJ material libraries are not yet imported.
The local bounds cover all frames. Renderer3D owns GPU upload and world-space
culling, not parsing or mesh files. `assets/catalog.hpp` enumerates rooted
regular files with explicit path, depth and entry limits, without following
symlinks. Both APIs work in a headless CMake build.

In an isolated 1000-triangle CPU fixture, direct OBJ decode used 116,641 B
peak vs 224,401 B for explicit export+decode; both retained 108,329 B. This
is AssetServer payload accounting, not allocator RSS or GPU memory.

## Native file metadata comparisons

`assets/file_metadata.hpp` separates already-open observation from path
admission and ownership. `file_observe` uses one native POSIX fstat or the
Windows HANDLE queries, never opens/closes the handle. Failure preserves
the output value (errno; on Windows the underlying GetLastError is kept).
`FileMetadata` contains identity, logical size, modification/change
timestamps and regular-file classification; there is no wire encoding.

- `file_same_identity`: full device/volume and inode/file identity.
- `file_same_size_and_times`: logical size and exact native write/change
  timestamps for already-established identity.
- `file_same_snapshot`: identity plus size and timestamps. Type/mode and
  other caller-specific admission policies remain separate.

POSIX stores seconds and nanoseconds (macOS native timespec member names).
Native-stat overloads remain for catalog/rooted identity and editor
target confirmation, and read only the fields required by their policy.
Windows uses the actual [File ID](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-file_id_info)
(volume + all 128 bits), [basic information](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-file_basic_info)
(last write and change, raw 100ns ticks), and
[standard information](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-file_standard_info)
(logical file size). It requires native HANDLE, not a CRT descriptor; no
unsupported-query fallback to a path, creation time or low precision.
Non-disk handles reject; directory/device/reparse classifications do not
count as regular. The Win32 observations are separate queries, not atomic.
Actual filesystem timestamp precision and detectability differ; metadata
equality is not byte-content equality, locking or a filesystem transaction.

Worker, PCM, shaders, vngpck, SchemaFile, Level, MatchSave and admission
readers use one compact value. Existing Linux open/close, permission,
path confinement, publication and error behavior are preserved. Native
stat144→FileMetadata64 bytes on Linux x64; actual one-entry pack metadata
223→143 bytes with the same package bytes and payload. MinGW
compiled a true PE x64 native fixture; no Windows/macOS execution claim.
The rest of the non-Linux file backends remain open.

## Exact native descriptor transfers

`assets/file_io.hpp` provides `file_read_exact`, `file_read_exact_at`
and `file_write_exact_at`. A single native loop retries EINTR, advances
after positive short transfers, and returns immediately when all bytes
have transferred. Each request stays within the native signed count;
the positioned operations reject an unrepresentable signed offset/span
with EOVERFLOW before issuing I/O. Empty transfers are no-ops; null
nonempty buffers report EINVAL; premature EOF or zero write progress
reports EIO. Native syscall failures remain in errno.

The caller retains descriptor ownership, type/path checks, source limits,
snapshot verification and publication. A failed transfer may have moved
a prefix and does not roll back file or buffer contents. The atomic writer
is still the separate publication mechanism; positioned writes require a
descriptor without append semantics. Worker/schema/MatchSave and the
existing admission file reader share exact sequential I/O; admission's
separate end-of-file check remains. PCM's memory path stays a bounded
direct copy; native WAV and vngpck share positioned transfers. No extra
resident memory, allocations or syscalls. This is native POSIX descriptor
I/O, not a fully implemented Windows/macOS filesystem backend.

## Atomic chosen-path writer (V266)

`assets::write_file_atomic` is a shared caller-chosen destination API for
packaging, Level, saves, settings and tools; it is distinct from confined
AssetServer reads. The caller borrows the stream during the callback and
must not close or retain it. Publication occurs only after writer success,
a clean stream indicator, successful flush/fsync and stream close.
Create-only publication remains atomic no-clobber; replace mode retains
regular-file/absent-destination checks. This is not a filesystem CAS or
a guarantee against every concurrent pathname mutation.

A native C++ exception from the writer is contained as failure (EIO).
A callback returning false without a reported errno means ECANCELED;
stream/IO failure without errno maps to EIO. Preserve the first failure
errno across stream close, descriptor close, temporary unlink attempt and
path-buffer free. Setup allocation/descriptor errors keep their status.
The original file is not published over on a failed write; temporary
cleanup is attempted before return (filesystem refusal to unlink remains
possible). Callback termination, signals, abort and violations of the
borrow contract are not caught.

The controlled native fixture previously observed an escaped exception,
one still-live temporary descriptor and one leftover temporary sibling,
with the original content intact. The same fixture after the fix returns
false, closes the descriptor and leaves no temporary sibling. The Linux
regression checks 32 create-only and 32 replacement throwing callbacks,
reported and unspecified failures, allocation/temp-open/fdopen failures,
injected flush/sync/close errors with first-error preservation, an actual
native EFBIG stream error under a temporary per-process file-size limit,
and exact successful retry. Existing create-only/competing-target and
special-file rejection tests remain in the regular AssetServer suite.
No claim of global absence of leaks or arbitrary native callback isolation.

Actual Level save regression comparisons (3 AB/BA process pairs, CPU1)
retain identical data/digests and requested ECS bytes. At 4096 custom /
100k actual rows, p50 126.541→139.137 ms and p95 160.219→145.394 ms;
smaller and dense tested cases had lower p50 (mixed filesystem timing,
no throughput or general performance improvement claimed). The additional
error checks run once per file, not per entity.

## Build and verification

```sh
cmake -S modules/assets -B /tmp/vein-assets -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-assets -j2
ctest --test-dir /tmp/vein-assets --output-on-failure
/tmp/vein-assets/veingine_assets_test --benchmark
cmake -S examples/assets -B /tmp/vein-custom-resource -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-custom-resource -j2
/tmp/vein-custom-resource/veingine_assets_demo
```

Benchmark on Arch, cores 1/2/3 (two workers + owner), 10k unique 8-byte
in-memory custom assets, bounded 128 outstanding work and 32-byte blocks.
Final run: 20.16 ms for all requests/load/publication, 20 × 1M randomized
handle lookups p50/p95 9.88/10.10 ns; metadata 1,261,808 B, resident+keys
748,890 B, payload peak 748,898 B, all reclaimed after release. Earlier run
12.51 ms and 9.72/10.31 ns. This is a tiny CPU resource microbenchmark, not
disk throughput, game FPS, GPU upload time or universal performance.

Tests: file and memory loading, key normalization, path escape/symlink/FIFO,
wrong server/type, refcount/cancellation/revive, bounds/memory/alignment,
queue/pump limit, failed/successful reload, shutdown, bad output pointer,
thread identity, all bytes reclaimed. Actual GPU integration tests verify
texture replacement in pixels and rejected malformed mesh reload, indexed
textured mesh, audio PCM reload and Lua callback reload using unchanged ECS
handles. Standalone ASan/UBSan/LSan core, audio and script; full aggregate GPU
and network integration smoke.

Future: automatic dependency graph/rebind and platform file events, load priorities,
frame-budgeted GPU streaming, more image/model/font/audio codecs. Use
measured budgets and tests before adding abstraction.

### Raw-byte sources

`veingine/assets/raw_bytes.hpp` provides `raw_bytes_asset_loader()` and immutable `RawBytes {const uint8_t *bytes; size_t size;}`. Register it with AssetServer when an owner-side consumer needs unparsed source content, e.g. a font face. Decode copies the validated `AssetInput` into one arena allocation (header and bytes); empty input is represented by null bytes and size zero. The loader declares a distinct payload type, uses the existing global budget and owner lifetime, and needs neither backend finalization nor a custom destructor. Do not retain the pointer through release, pump, reload or server destruction. Failed reload preserves the earlier revision; failed initial decode releases source/arena storage (the live entry key remains until its final release).

Veinbash requests a rooted `.ttf` through this loader, passes the resident view to `ui_font_build_memory` synchronously, releases the temporary font source and only then creates a world borrowing immutable scenario data. No direct file read in the game client. Tests verify typed registration, independent input ownership, empty and binary sources, reload, budget refusal and final payload reclamation.

## Portable typed asset references

A portable ECS schema field can declare `asset:KIND`. Its value is a
normalized relative UTF-8 path; any variant is a separately authored field.
The stable kind is an ASCII identifier, not a native loader index or an
inference from a filename extension. The asset kind catalog copies and sorts
its caller-supplied bindings within an explicit aggregate key-byte budget.
It validates Server ownership, exact type tag and registered loader context.
Different consumers may map the same kind to different registered types (e.g.
CPU collision geometry and GPU presentation meshes); there is intentionally no
global default loader. Catalogs borrow the AssetServer and own no asset leases.

The schema `asset_reference_request` helper checks the descriptor, path and
catalog binding before acquiring one ordinary strong native reference to the
disk or mounted-pack asset. An empty optional path is unassigned, unknown
kind and incorrect native type are distinct errors, and a failed request
does not overwrite the caller's lease. Loading is asynchronous:
`asset_reference_ready` validates the exact owner, type, path and variant,
then returns ready metadata without retaining or exposing a raw payload.
A previously ready revision remains valid during a pending/failed reload.
A memory asset using the same textual key is not a file/pack reference.
After use the owner thread releases through `asset_reference_release`, which
checks the precise native type and clears the lease only on success. A lease is
explicitly owned: do not copy it as an additional reference, and never
serialize a native handle. The catalog must outlive its lease users and the
server must outlive the catalog. See [ECSDB](ecsdb.md) and
[physics](physics.md) for the actual schema/physics integration.

### Resolve directly from reflected ECS storage

The overloads taking a validated Schema/native value or a live ECS
ComponentBinding read the selected text path directly. Before a native read,
the field index, type, offset and capacity are checked against the declared
storage; the ECS overload additionally checks the actual registered component
size, alignment and storage kind and the live world-local entity. A missing
optional component supplies an empty path. A stale entity, malformed
descriptor or wrong storage layout cannot initiate IO. The caller must pass
the genuine binding in the given world; a layout match alone does not make
an unrelated component the same semantic type.

ECSDB uses its existing registry binding and Level uses the existing
Document schema/component mapping, including custom asset fields. Neither
copies a path into another authored representation or adds a per-frame query.
These are explicit cold preparation and publication checks, not automatic
asset loading on every ECS query. Revalidate the current authored field
before installing a candidate into a runtime render/physics component;
retain the existing lease until replacement is ready and committed.

For a Level document, `veingine/level/asset_reference.hpp` provides the
same operation with a stable ObjectId and document schema/property index
(`document_mesh_asset_field()` exposes the existing builtin descriptor).
It does not add a renderer dependency to Level. Resolve again by ID after load;
native render components must be rebound to the new ECS world. The returned
lease remains owned by the caller and is not saved or part of undo/history.
The existing viewport and chooser now use this shared preparation and
validation rather than a second resource-kind/path dispatch. No new editor
features, UI layout or authored file format are introduced.

The `veingine_level_asset_render_test` example proves the integration with the
actual GPU mesh loaders, two independent disk/pack AssetServers, a Level ECS
world and the existing renderer3d draw path. A pending or malformed candidate
is not installed; an old frame remains identical until a validated new
candidate is committed. A same-handle reload changes only the native revision,
and an independently mounted pack retains its original geometry. This is a
small integration fixture, not an automatic render streaming system.

Mutation admission is checked before dereferencing live native/ECS/document
storage on a request: the AssetServer must be on its owning thread and not in
a callback. Read-only ready checks still require the caller's existing
immutable read phase or owner-thread access. This does not grant concurrent
ECS writes or extend the world lifetime.

### Explicit texture / atlas sources

A portable single texture has the kind `texture`
(`assets::texture_asset_kind`); the VATL atlas clip asset has
`animation.atlas` (`animation::atlas_asset_kind`). Kind names designate
semantic affinity, not filename extensions or native registered type IDs.
The caller's catalog binds these to an exact GPU texture loader with its
filter/format/context and the native AtlasData loader. Identical keys and
variants on independent AssetServers have independent native handles.
The existing generic resolver also accepts the new native reflected
source values. The renderer2d transaction validates both leases together
if a sprite/atlas pair is being replaced; the binding writes neither
component until both are ready and compatible. The caller retains and
releases each lease, so multiple entities can share the same resident
texture and clip. See [Scene](scene.md) for the actual ECSDB workflow.

### One skeletal source, separate native views

The stable `animation.rig` affinity is mapped to the CPU RigData loader or
GPU SkinPalette loader by separate explicit catalogs. The one sparse
RigSource path/variant can be resolved twice through ECSDB using those
catalogs; no duplicate authored metadata is required. Native loaders both
use the same VRIG decoder and retain only a source length + existing
CRC32C fingerprint in addition to the already canonical skeleton layout.
This fingerprint detects accidental mixed file revisions (including changes
only to animation matrices). It is not a cryptographic identity, signature,
or security boundary. It is not serialized and does not change VRIG or
VNGPCK bytes. CPU clip matrices and GPU buffer data remain owned by their
existing native assets, with no extra per-entity payload.

`schema::asset_reference_native_admit` centralizes the owner-thread and
native type-tag check used by typed sprite, atlas, rig and palette consumers.
The ordinary schema resolver still validates the exact catalog mapping,
source path, variant and actual registered native context.

For replacement semantics see [Scene](scene.md): different source/variant
leases can be prepared atomically; same-handle reload needs coordinated
revalidation before rendering, or an immutable pin while the pair is live.

### Bounded ready-resource read passes

`assets::ReadyReadPass<T>` in `veingine/assets/read_pass.hpp` is an
optional, allocation-free cache of the last exact native asset resolved by
a read phase. It does not own or pin assets. The caller must supply the
actual native payload tag; an explicit registered type is admitted once,
or a zero type selects a matching native tag per handle. A hit matches the
complete owner/slot/generation tuple and the server's ready-payload epoch.
A miss, including null, can be reused only at the same nonzero epoch.
Publication/replacement and final release of a ready asset change the epoch,
so sequential re-use of a pass cannot access a previously destroyed
payload. A pending/failed reload of an already ready asset retains the
same published payload; no new generation or revision is invented.
An exhausted epoch disables cache reuse.

This is not a synchronization mechanism: use only with a live AssetServer
and retained leases, on its owner or in an immutable read phase without
concurrent mutation or reentrant loader callbacks. The returned pointers
are borrowed, not owned; never retain them in ECS components, across a
server destruction, or beyond a native read phase. Begin a fresh pass for
ordinary frame traversal. The epoch check additionally protects against
sequential publication/release between calls. No extra per-asset table,
matrix copy, string path lookup, or per-player memory is introduced.

The cache miss uses `asset_get_ready`: a single native slot lookup
validates owner/generation/type/tag and returns the ready payload and
optional exact revision. It does not construct an AssetInfo then perform
a second slot lookup. One-shot playback/pose APIs also use this path
directly without constructing a read-pass cache.

## Direct immutable package entry access

`asset_pack_read_entry(pack, entry, output, size)` reads the exact borrowed
`PackEntry*` from `asset_pack_find` or `asset_pack_entry` on that live pack.
The entry must not outlive the pack. Copies, pointers to other live packs,
misaligned/out-of-range addresses, wrong buffer size and null nonempty
outputs are rejected before accessing caller-supplied entry data. The key
API shares the same actual read kernel. Both preserve the pinned file
snapshot checks before/after positional reads and CRC32C verification.
There is no new wire format, trust boundary or caller-defined raw offset.
The CLI verify/unpack and the packed server use this direct read.

The packed server stores either the owned key or the borrowed immutable
TOC entry in the existing metadata pointer slot. It does not duplicate
a canonical packed key or search the table again in each worker/reload.
The server destroys resources, drains/joins workers and only then closes
the pack. Borrowed keys are never freed as owned strings. Existing type,
variant, file/memory identity, normalized alias, cancellation/revival and
revision rules remain authoritative.

V222 benchmark: actual 20,000 distinct 16-byte resources in a 2,660,040-byte
package with 93-byte keys (including terminator); warmed file cache, same
host, one worker, two sets of 13 alternating baseline/candidate trials.
Every source payload matched, all 20,000 native resources were published
and released. The resident requested payload budget decreased from
3,140,000 to 1,280,000 bytes (1,860,000 duplicate key bytes removed); metadata
remained 7,083,304 bytes. Actual 80-byte measured resident+source budget
failed before the baseline request (key alone 93 bytes) but succeeds with
64-byte resident on the new server.

| Workload, milliseconds | Baseline / candidate p50, run 1 | Run 2 |
|---|---:|---:|
| Sequential indexed read | 13.755 / 10.524 | 14.034 / 10.894 |
| Random find + read | 25.030 / 19.944 | 25.691 / 21.031 |
| Actual AssetServer request through publication | 34.900 / 20.051 | 45.843 / 25.678 |
| CLI verify | 21.876 / 20.484 | 23.110 / 19.202 |

The 12th ordered observation out of 13 for CLI verify was 23.051→27.772 ms
in the first run (regression), 28.324→23.599 ms in the second. Actual server
was 50.734→38.444 and 56.969→45.712 ms. These are isolated small-resource
workloads, not a generalized asset-loading or game-FPS guarantee.

A separate 13-pair enqueue-only timing shows the explicit trade-off:
the owner-side request loop p50 for the same 20,000 distinct keys rose
12.340→17.710 ms (about +0.27 µs/request), while the 12th observation fell
21.706→19.967 ms. Lookup is now done once on the owner rather than twice
on the worker; no owner file IO. Total request-to-publication improves
and duplicate resident memory drops, but owner enqueue is not universally
faster. Optimize the TOC working set/lookup separately.

## Compact mounted package metadata

The wire TOC contains 24 bytes of little-endian numeric metadata in each
record in addition to the canonical key and its terminator. Mounting
already decodes the numeric fields into immutable native entries. V223
compacts each validated key into the front of the existing TOC buffer
after checking the wire CRC, without overwriting unread records. Only
after all entries, lengths, order, offsets and the pinned file snapshot
have been validated does it attempt to shrink the buffer. Key pointers
are rebuilt before any entry is exposed. If the shrink fails, the original
allocation remains valid and is counted in full. Empty packages do not
allocate dummy entry or key storage. Neither the file format nor package
limits, payload CRC, snapshot checks or borrowed entry lifetime change.

Actual 20,000-entry V222 package, same binary fixture, same host, warmed
cache, 13 alternating baseline/candidate trials. Each trial checked all
20,000 payloads and 200,000 deterministic permuted-key lookup identities.

| Measurement | V222 | V223 |
|---|---:|---:|
| Requested retained metadata bytes | 2,980,184 | 2,500,184 |
| Mount median (ms) | 6.620 | 6.726 |
| Lookup median (ms) | 67.607 | 66.048 |
| Lookup 12th of 13 observations (ms) | 72.360 | 76.330 |

A second set of 13 alternating trials retained the same exact byte counts;
mount median 6.278→6.474 ms, lookup median 64.591→65.437 ms, lookup 12th
observation 74.072→74.204 ms.

480,000 bytes (24 bytes per entry, 16.1% of the measured pack metadata)
are removed. The reported byte count excludes allocator bookkeeping.
The small timing differences and upper-tail lookup regression do not
establish a reliable speed improvement. This is a memory optimization,
not a whole-game performance claim.

## Portable authored PBR materials (VMAT)

The renderer's existing `PbrMaterialAsset` memory descriptor contains
process-local `AssetHandle` values. It is not a durable resource format.
`renderer3d/material_definition.hpp` instead provides a typed AssetServer
loader and a portable authored definition. The common native PBR factor
codec/validator is shared with the existing runtime material path: opaque,
alpha blend/cutoff, normal motion, bend, terrain layers/patches and semantic
texture roles use the same rules. Existing v6/v7 runtime bytes are unchanged.
No game-specific asset names or extensions are recognized by the loader.

VMAT v1 is little-endian: magic `VMAT`, u32 format version, canonical
308-byte common factor block (including its factor version), then nine
ordered semantic reference records. Each record is u32 kind byte length,
u32 path byte length, u64 variant, then exact UTF-8 kind/path bytes, without
terminators. The order is albedo, ORM, normal, emissive, team mask, layer
albedo/ORM/normal arrays, layer-control texture. An absent role has both
lengths and variant zero. The decoder rejects unknown flags, inconsistent
layer/normal configuration, invalid paths/kinds, embedded NUL, truncated or
trailing bytes, and per-reference/AssetServer budget violations. The loaded
definition owns one compact factor block plus references/strings in its
arena; it does not duplicate a resident runtime material or create GPU
objects.

Authoring and native lifecycle:

1. Construct `PbrMaterialDefinitionSource` with scalar parameters and explicit
   canonical catalog kind/path/variant references. All runtime handle fields
   must be empty. Use `pbr_material_definition_size/encode` and explicit
   `PbrMaterialDefinitionLimits` (kind/path limits include NUL). Register
   `pbr_material_definition_loader` with limits alive until server destruction.
   Ordinary disk, immutable VNGPCK and memory requests use one decode path.
2. On the AssetServer owner thread, call `pbr_material_binding_begin` with
   the existing typed kind catalog and an empty caller-owned binding. It
   pins the current ready source revision and validates all assigned kinds
   against native 2D/array tags before requesting any textures. A partial
   request failure releases the candidate's refs and pin, leaving the
   destination unchanged; workers do not recursively request dependencies.
3. Pump the AssetServer normally. `pbr_material_binding_read` verifies exact
   source revision and each typed path/variant lease, then invokes the same
   native material resolver used by rendering to validate color space and
   layer dimensions. It returns an unchanged destination on wait/failure.
   On success, the caller may encode/request the existing runtime material
   from memory and use its handle in an ECS MeshRenderer. The binding is
   not a serialized asset and does not create per-entity allocations.
4. Keep the binding, catalog and server alive while derived runtime
   consumers exist. Release runtime consumers first, then
   `pbr_material_binding_release` on the owner thread. The source pin
   blocks source reload; release/rebind explicitly to change the authored
   definition. Ordinary texture leases allow existing AssetServer reload
   semantics; the read operation revalidates the current ready payload.
   Do not copy a live binding. A foreign-thread release returns BUSY and
   leaves ownership intact.

This is a portable typed material capability, not a general recursive asset
dependency graph, automatic source hot-reload, or material importer.
The [Viewer VMAT inspector](../tools/viewer/README.md#authored-pbr-material-inspector-vmat)
uses this same native binding for packaged resources. Veinbash's existing Lua material authoring still uses the
same runtime path; no game content was converted. The native regression uses
actual textured PBR and layered terrain draws from disk and VNGPCK, compared
byte-for-byte against independently acquired native texture handles.

## Compact resident metadata

The loader's `AssetArena` is a staging/finalization allocation context.
Once admitted, the immutable resident object owns only its block chain.
The owning AssetServer is already known, and allocation status is meaningful
only inside a loader callback. The native slot therefore retains the chain
head, not a second resident arena containing the same owner pointer and
unused status. A shared `arena_clear_blocks` loop releases the exact budget
on retirement, successful replacement and whole-server teardown. Staging
arenas still reset their allocation status on clear. Failed reload leaves
the old chain and revision intact; a finalization candidate rejected after
returning an arena-owned native object gets its destroy callback before the
candidate blocks are freed.

A free metadata record uses the same storage for its free-list link that an
admitted record uses for its resident head. These are disjoint lifetimes:
canceled but still draining work remains admitted, and a released slot only
joins the free list after its resident chain is destroyed. No generation,
key, variant, pending work, pin or reference semantics change.

The ready revision and last status now live in the existing hot slot. An
exact nonzero loader detail is kept in cold metadata with an explicit
presence bit in previously unused slot padding. Typical ready reads and
successful info reads no longer touch cold metadata. Nonzero detail is not
restricted to failure: the regression verifies INT_MIN/INT_MAX success
diagnostics and their later reset. `AssetInfo`, native handles, serialized
keys and typed leases are unchanged. The native owner/read-phase rule
remains unchanged; this is not a new concurrent mutation API.

On the Linux x86-64 Release fixture (actual native AssetServer resources,
same byte content, same capacity and ownership), the hot slot remains
40 B. Cold metadata 72 → 48 B. Requested metadata bytes, excluding
allocator bookkeeping:

| Actual resources/capacity | Before metadata | After metadata | Resident payload unchanged |
|---:|---:|---:|---:|
| 10,000 | 1,272,272 B | 1,032,272 B | 508,890 B |
| 100,000 | 12,269,776 B | 9,869,776 B | 5,188,890 B |

Seven counterbalanced process triples, each 12 interleaved rounds per
method of one million native handle visits, same exact sum and content.
Median of run medians (ns per visit at 100k):

| Method | Before | Final |
|---|---:|---:|
| Raw typed ID lookup | 23.118 | 22.520 |
| Native ready lookup, required type and tag | 37.702 | 24.841 |
| Native ready lookup, tag with optional type omitted | 38.562 | 25.481 |
| AssetInfo, full native status/type/ref/revision/error | 27.098 | 13.518 |

The candidate storing revision hot but the complete error cold (56 B
metadata) had tag-only ready lookup 21.985 ns but info 27.135 ns. The final
48 B layout is chosen for the memory and info benefit. Small 10k raw lookup
9.479 → 9.825 ns; small typed/info improved or remained near prior timing.
Upper-tail measurements vary. No hardware cache-counter, all-workload
speedup or game FPS claim.

## Compact native arena blocks

A native arena block always reserves exactly its header size plus its
capacity. The old independent total-size field duplicated that arithmetic.
The same shared release loop now derives the allocation byte count from
the validated immutable capacity. Linux x86-64 native block header
32 → 24 B, allocation/growth policy, source bytes, resident payload
contents and public API unchanged. Alignment padding uses the actual
header size, and still conservatively reserves for over-aligned data;
no pointer adjustment or relocation of published data.

Native regression checks single allocations with alignments 1, 2, 4,
8, 16, 32, 64, 128, 256, 1024, 4096; each with a measured exact hard
budget and one byte less, eager-reserve rejection/exact fallback, actual
pointer alignment and data, repeated mixed-alignment multi-block reload
and complete release. The measured 16-byte aligned single allocation
stays at 58 requested bytes including key: the 8 B header saving is
consumed by alignment padding. Other tested single allocations save 8 B.
No blanket assertion that every possible block layout saves 8 B.

Actual 10k tiny native resources retained payload+keys 508,890 → 428,890
B; 100k 5,188,890 → 4,388,890 B (800,000 B saved, 15.42%), metadata unchanged
at 9,869,776 B for 100k. Combined with the preceding metadata optimization,
the same 100k fixture has 3,200,000 B less requested metadata+payload
(17,458,666 → 14,258,666 B, 18.33%). Seven interleaved process pairs:
100k typed ready lookup p50 19.830 → 18.856 ns, release 22.027 → 18.823 ms,
load 86.486 → 86.815 ms; small lookup 13.420 → 13.598 ns. Timings are
variable; no general speed/FPS claim. Exact digests and complete reclaim.

Actual Veinbash authored river smoke with the same session fingerprint,
bridge route 1411 ticks, 9 meshes/9 draw calls/48,556 triangles and
render scratch 1,027,736 B: resident asset payload 905,928 → 904,144 B
(1,784 B, about 0.20% in this small scene). Actual 960×640 SDL/Mesa
frame every RGB pixel identical. This is native software-rendered
validation, not owner GPU performance or a game art change.


## Typed shader sources

`veingine/assets/shader_source.hpp` publishes immutable `ShaderSource`
with an exact byte length (nonempty, NUL-free, signed 32-bit backend length
limit). No extra terminator, no backend objects, no source filepath in a
resident shader. Rooted file, memory and mounted vngpck requests use
`shader_source_loader()` and `shader_source_type_tag()`. Worker allocation
uses the ordinary source and arena budgets; failed decode/reload obeys
AssetServer's ready revision and diagnostic policy. The compiler, not the
asset worker, validates shader language syntax and interface compatibility.

Register the loader, retain the two source handles and pump the server.
`graphics::shader_asset_program_update` accepts their native tag and
settled successful revisions; code and API example in
[shader rendering](scene.md#typed-shader-source-programs). Two reloads
requested together can finish at different times: enqueue both before
updating the program. A failed stage leaves its resident source revision
accessible for other consumers, but does not permit the program to link
an unintended mixed pair. Optional disk watches can schedule both stages
using one bounded check, while the program retains its previous executable
until the required settled revisions are valid.

The historical caller-chosen `graphics::shader_link_files` is still
supported; it delegates the read to the assets module, using
`shader_source_read_file` with its existing one-MiB limit per file.
`ShaderSourceFile` owns the temporary file buffer and must be released via
`shader_source_free_file`. It is intentionally a different type from the
borrowed resident view. Uses the shared regular-file descriptor admission,
exact descriptor reads, before/after metadata comparison and one allocation.
Caller-chosen paths are not AssetServer-root-confined. Rooted or packaged
game/mod sources should use the typed loader, not the compatibility API.

## V311 — bounded native completion wait (2026-12-28)

- Actual audit: Veinbash synchronous startup used SDL_Delay(1) even if
  the worker had completed. Add asset_wait_completion(server, ms):
  owner-only, completed queue predicate under existing mutex, timed
  monotonic native wait, no publish/callback/ownership change.
  Zero probes; UINT32_MAX invalid; timeout/spurious/idle/foreign owner
  BUSY; caller owns overall deadline and pumps then checks exact result.
  New worker completion signals only if owner waits. No per-asset bytes;
  native AssetServer432→488B on Linux x64, old hot field offsets unchanged,
  waiter flag shares lifecycle padding. Native timed conditions use
  CLOCK_MONOTONIC on Linux, relative waits on Windows/macOS code paths
  (not native-tested there). Startup retains its original 5s deadline,
  rejection/cancellation and pending cleanup contract, no artificial sleep.
- Standalone Werror21/21 including actual timeout, idle/zero, foreign
  owner, ready-before/after-wait, no early publication, failed reload
  preserves old revision/value, 256 completion races, partial create
  rollback including both condition variables.
- Actual authored disk file through startup request_ready with real
  workers, five AB/BA paired processes on CPU2,4, exact digests:
  100 sequential requests median119.494→5.840ms (~20.5×);
  1000 1232.841→38.286ms (~32.2×). Real first rendered match/capture
  after ECS menu Start on same map seed0 generation2, seven paired
  warm-cache runs, Linux SDL/Mesa: process-to-marker median1266.934→
  1180.776ms (-6.8%, 5/7 paired improvements). 960×640; all 7 candidate
  RGB frames equal an actual baseline frame. Two baseline variants differ
  22/614400 pixels, max73; no new candidate variant. This is measured
  Cloud startup, not owner hardware FPS or general load speed.
- Actual interleaved request/pump stream 10k/100k typed raw/finalize assets,
  1/2 workers, windows64/256/4096, five pairs per condition. Exact digests
  for all 24 workloads; median elapsed changes mixed (-43.5% to +63.6%,
  latter 10k/two-worker typed window4096). Earlier layouts moved hot fields
  or showed noisy tails; final layout preserves old offsets and a cold
  condition. Eleven repeated pairs of the worst 10k/two-worker typed
  condition: 17.438→17.531ms (+0.5%, exact digest) versus same-binary
  V310 A/A medians14.912/12.233ms; 100k narrow-window typed
  261.810→174.917ms, but same-binary A/A178.574/297.598ms.
  This confirms substantial scheduling noise, not a general throughput gain.
  No claim of general async throughput improvement; serial
  startup only proven. Independent resource group batching remains open.

Release Werror CPU288/288 (287 in 73.19s + font fixture 0.04s), SDL/Mesa GL56/56 (363.89s), relocated SDK14/14,
AssetServer ASan/UBSan21/21 (1.54s), focused native TSan4/4 (0.77s), five repeated native wait tests (0.50s). LSan disabled; no owner
GPU, native Windows/macOS, .NET or binary revalidation.

## V312 — bounded grouped startup admission (2026-12-28)

- Core AssetServer exposes immutable configured pending capacity and worker
  count; no new queues, worker threads or resident metadata. Veinbash
  owner-only startup helper accepts stable caller-owned rows (null path
  explicitly omits optional resource) and requires all handle fields zero,
  no unrelated pending work. Admit chunks bounded by configured pending
  capacity and optional smaller caller limit, with one original 5s deadline
  per chunk. Reuse actual request/pump/native completion wait; finalize
  remains owner-only. Exact cache-hit/duplicate/type/variant refs retained
  once per row. On failure release every newly acquired reference in
  reverse order, including earlier chunks; reset outputs, preserve existing
  leases, no retry of ambiguous limits or extending deadline. Canceled
  workers drain under deadline or regular quiesce teardown. Admission
  BUSY is unavailable, not falsely reported as a wait timeout.
- Actual independent PBR texture rows (optional/layered channels), cursor
  textures and authored audio clip manifest use this helper; material
  encoded after its required handles are ready, cursor dimensions checked
  before publishing, audio clip rows copied only after success. All data
  stays authored, no second loader or persistent per-asset storage.
  PCM expands to full samples in staging and mixer finalize; explicitly
  restrict outstanding PCM group width to configured worker count. One
  worker serial by design, two workers can overlap. Transient request
  row array only, existing owned clip paths reused.
- New native test proves two workers begin actual disk decode before either
  completes and owner-only finalizes; 28 indexed decode/missing/throwing
  failures across chunks; exact preexisting cache refs, duplicate keys,
  type/variant identity, capacity1/2/3, explicit admission bounds, budget
  and resident limit rollback, unrelated pending/foreign owner, timeout
  and quiesced rejection. Existing startup and actual recorded-audio
  tests pass. No broad dependency graph or automatic hot reload claim.
- Paired real disk raw typed loads (pre-diagnostic B success path unchanged),
  CPU2,4, five pairs per 20 workload conditions; exact bytes/digests and
  resident requests in all. 1000 client.lua variants, native capacity8:
  one worker59.015→31.645ms (-46.4%), two40.692→25.308ms (-37.8%);
  one-worker peak10695634 unchanged; two-worker peak10695634→10706268B.
  64 licensed font variants two workers/cap8:42.456→27.883ms (-34.3%),
  transient peak49385320→50145040B, same resident48625600B. Mixed
  cap1 controls and one-worker 16-font/cap8 +42.7%, scheduling noise
  and tradeoffs, no generic throughput claim.
- Actual recorded audio source through client_audio_load, seven pairs:
  production one worker/cap8 37.197→40.405ms (+8.6%, same peak4323540B);
  two workers/cap8 49.951→37.155ms (-25.6%) peak4323540→8643438B.
  Exact stats49 ready,66 requests,16 hits,50 publications,3443B
  resident. Aggressive earlier PCM group cap8 (one worker) peak10083505B,
  only modest speedup; rejected to limit staging. No generated audio.
- Actual SDL/Mesa first rendered same map (seed0/generation2) after
  ECS menu Start and captured frame, nine paired warm runs, process-to-
  marker median1110.255→1173.598ms (+5.7%, 4/9 pair wins).
  No proven whole startup speedup; rendering dominates and timings
  vary. All 9 candidate frames match one of the two actual baseline
  RGB variants (960x640, variants differ22/614400 pixels max73).
  These are Cloud measurements, not user hardware or game FPS.
- Exact final diagnostic-B repeat: 7 pairs first frame 948.904→971.652ms (2/7 wins), baseline A/A 965.807/969.215ms. No full-startup speed claim.
  disk, 1 worker(s), cap8: 45.972→27.922ms; peak 10695634→10695634B, exact payload/identity counters.
  disk, 2 worker(s), cap8: 37.708→18.604ms; peak 10695634→10695634B, exact payload/identity counters.
  audio, 1 worker(s), cap8: 46.152→40.477ms; peak 4323540→4323540B, exact payload/identity counters.
  audio, 2 worker(s), cap8: 44.927→33.607ms; peak 4323540→8643438B, exact payload/identity counters.

Release Werror CPU289/289 (60.84s), SDL/Mesa GL56/56 (271.92s), relocated SDK14/14,
ASan/UBSan4/4 (2.56s), actual native AssetServer group TSan1/1 +5 repeated passes. LSan disabled; no owner GPU,
native Windows/macOS, .NET or binary revalidation.
