# ECSDB

The database is an immutable reflection-to-ECS binding, not another simulation database. The ECS world owns component values. `schema::Schema` declares the stable name, typed reflected fields, defaults, storage descriptor and optional pure native invariant once; `ecsdb::Binding` associates this schema with an already registered world-local component ID. Existing ECS `ecs_require` remains the sole authority for insertion dependencies. A registry never creates a second storage pool of live entities.

A reusable, aligned `Draft` represents an external composition before publication. Lua can author `{motion={speed=2.25}, swimmer={}}`; a tag is a real zero-byte component, not a kind dispatch. `draft_value` exposes validated native prototype bytes for a bounded asset loader. A draft can spawn actual ECS membership atomically with ECS dependencies; reflected data initializes the actual dense/sparse storage during the ECS transaction. No string matching or reflection is needed in hot ECS queries.

The component codec is in `schema`, so ECSDB compositions, net replication, and level persistence reuse the same portable little-endian payload. Schema signatures include stable name, explicit semantic version, property key/type/order and text capacity—not host memory offsets, storage strategy, or ECS IDs. They detect compatibility mismatches, not cryptographic authenticity. Text uses zero-padded fixed-width UTF-8 bytes; scalar values exclude native padding; tags encode to zero bytes. Decode stages and validates, then publishes. Native unreflected fields are preserved in net updates. New level format V3 writes binary payloads; legacy V1/V2 loading is retained solely for old documents. Net snapshot messages now use a matching schema fingerprint; old packets are deliberately incompatible. Transport sequence and authority remain independent from component reflection.

Current limitations: schema field types are scalar f32/f64/32–64bit integer/bool and bounded UTF-8; arrays/blob/asset references and entity handles need explicit portable typed semantics and authoritative ID resolution. The registry borrows immutable schemas, which must outlive it. Each draft is single-owner, and binary wire input/output must not alias native component values. Lua number conversion rejects >53-bit integers, exact 64-bit values can be expressed by decimal strings. Component data validators are trusted native and must be pure. Runtime type registration of externally authored custom schemas uses the same SchemaFile/ECS registration API; no Lua-defined systems can bypass authority.

Network projection bindings now use the same `schema::ComponentBinding` as ECSDB; stable indices derive from schema-key order and a projection signature checks the set. A caller selects which components are allowed to replicate (authority), not how fields are serialized or which numeric IDs to assign.

Native asset loaders may copy validated aligned values into a reusable draft using `draft_set_native` and instantiate a uniform composition with `draft_spawn_many`; the ECS reserves/bulk-spawns the archetype, with no intermediate per-entity heap allocation or Lua reparse. Dependencies remain ECS-owned. The API does not silently infer components from species or names.

Native `scene::transform_schema()` lives in the owning scene module, provides the one reflected TRS declaration and checks the actual `transform_matrix` invariant. Level consumes it rather than defining its own transform field list. Stable parent-ID adaptation remains in level because ECS Parent contains a world-local handle, which is not a portable identifier.

`database_register` supports one atomic named schema bundle and dependency declarations; dependency defaults are the same required component's Schema initial value. Invalid/missing/cyclic dependencies cannot publish a partial type registry. Binding existing engine types with `database_create` remains available for modules that already own native registration.

`ecs_require` is the existing Bevy-style dependency mechanism: explicit prefab composition contains unique capabilities; derived requirements automatically attach shared infrastructure. The native bulk `ecs_spawn_many_values` writes authored data into actual dense/sparse rows on spawn rather than performing repeated `ecs_set` lookups afterward. Database drafts use that primitive with optional native-only extras. The exact same schema-set signature is implemented once in `schema`, and Lua numeric values now use a native schema conversion (no text formatting/locale round-trip).

Portable registry entries cache the exact payload size after validation. `registry_wire_encode/decode` reuse this metadata with the same primitive/native validation, rather than recalculating structural widths for every entity. Net `ReplicaFilter` is an explicit pure per-peer interest policy evaluated before packet entity IDs/data are written, with the packet limit applied to selected entities. Session receive pins the locally selected transport peer slot/generation; this is not account authentication. Game-specific fog/ownership policy still belongs to the authoritative match layer.

Typed RPC (`rpc/typed.hpp`) is an opt-in data-driven layer over the existing bounded raw RPC transport. Registered method keys derive stable sorted projection IDs; request and response use the same Schema Registry/portable codec, method signature includes name/direction and both schemas. `typed_poll` returns validated, borrowed native values only; wrong direction, mismatched signature, malformed payload or invalid native domain value cannot become a valid application event. Error status has no typed payload. One reusable registry wire/native buffer per endpoint, no per-call allocation. Game/account authority still belongs in authoritative match command handler, not just transport direction.


## Contents

- [Runtime status](#runtime-status)
- [Bounded snapshot encoding (V262)](#bounded-snapshot-encoding-v262)
- [Compact draft presence (V263)](#compact-draft-presence-v263)
- [Authored component diagnostics](#authored-component-diagnostics)
- [Trusted native C ABI (v1)](#trusted-native-c-abi-v1)
  - [Native composition queries (ABI v2)](#native-composition-queries-abi-v2)
  - [Multi-component selected-field queries (ABI v3)](#multi-component-selected-field-queries-abi-v3)
- [Restricted LuaJIT runtime queries](#restricted-luajit-runtime-queries)
  - [Explicit trusted shared-library loading](#explicit-trusted-shared-library-loading)
  - [Managed C# scripts](#managed-c-scripts)
  - [Asset reference resolution](#asset-reference-resolution)
  - [Live entity asset references](#live-entity-asset-references)
  - [Authored 2D sprite and animation composition](#authored-2d-sprite-and-animation-composition)
  - [Authored skeletal animation composition](#authored-skeletal-animation-composition)

## Runtime status

The canonical component draft and Lua authoring parser, trusted C ABI v1/v2/v3
query interface, shared-library host and optional managed C# host are
implemented. V184 extracted one canonical query kernel and exclusive ECS
read phase. V185 adds the cooperative native work limit to LuaJIT.
V196 adds a restricted, synchronous LuaJIT read-only runtime query over the
same kernel. V198 extends the native/managed ABI to multi-component and
selected-field projections through the same query/codec, not a separate library.
See [V3 query](#multi-component-selected-field-queries-abi-v3) and [runtime Lua queries](#restricted-luajit-runtime-queries),
[script budgets](script.md#native-work-budgets) and the [active roadmap](../ROADMAP.md).

## Bounded snapshot encoding (V262)

Live entity encoding can project actual native component membership through
the ECS bounded copy API, map IDs with the existing immutable registry and
order the resulting schema ordinals. Unreflected runtime IDs are omitted.
Both ordered projection and original scan use the same header, validation,
capacity/error and field codec; snapshot format and signature are unchanged.
A nominal 256-byte stack budget allows up to 64 actual IDs and there is no
new per-entity storage or temporary heap allocation. Catalogs of <=16 use
the scan, the projection output budget is capped at one quarter of registry
size, and dense/active-sparse candidate work is capped at half its size.
These are technical performance cutoffs, not component, world or wire
limits. If either budget is exceeded, or a scheduler access scope is checked,
the original declared-component scan is used. Domain validators remain
unchanged. Draft encoding uses the separate [compact presence traversal](#compact-draft-presence-v263).

Reproduce with standalone `examples/ecsdb` CMake project or root example
`veingine_ecsdb_snapshot_demo <schemas> <entities> <present> <foreign>`.
Three paired Cloud GCC14 Release AB/BA process runs (3 timed, 1 warmup each,
CPU1) use real mixed sparse/dense entities and exact canonical snapshot
bytes; every row is decoded and checked outside timed encoding. Median
per-process p50/p95:

| Catalog / actual reflected / foreign active | p50 before → after (ms) | p95 before → after (ms) |
|---|---:|---:|
| 4 / 4 / 0 | 9.636 → 10.256 | 11.212 → 10.950 |
| 16 / 4 / 0 | 19.608 → 17.267 | 19.616 → 19.185 |
| 32 / 4 / 0 | 29.892 → 12.639 | 30.943 → 15.151 |
| 64 / 4 / 0 | 58.424 → 12.972 | 71.499 → 13.616 |
| 64 / 63 / 0 | 168.784 → 177.266 | 172.051 → 179.478 |
| 256 / 32 / 0 | 336.964 → 130.567 | 350.123 → 131.300 |
| 1024 / 4 / 256 | 812.088 → 59.250 | 868.921 → 70.672 |
| 32 / 4 / 256 | 35.081 → 29.678 | 46.805 → 34.705 |
| 4096 / 4 / 0 | 3162.839 → 15.158 | 3206.932 → 16.595 |

All rows: 100,000 live entities plus foreign control. Exact byte sizes,
FNV-1a digests and requested ECS allocation bytes agree across all runs;
4096-type scenario 6,000,040 encoded bytes, digest 8146ba0ddd4cb190,
6,510,052 ECS bytes. Small/full-composition cases have modest measured
regressions (p50 +6.4%/+5.0%), so this is not a universal acceleration.
No claim of full game FPS, WAN throughput or hardware cache counters.

## Compact draft presence (V263)

A reusable Draft stores one bit per canonical registry ordinal instead of
a byte flag. The last partial word is zero-initialized and only registered
ordinals are ever marked. A single word cursor skips untouched groups and
visits set bits in canonical order. The shared encoder accepts the next
ordinal from either live membership projection, direct scan or the draft
cursor; validation, wire signature and format are unchanged. The same
cursor traverses reflected values for both passes of draft composition;
actual native IDs are still sorted and resolved through existing ECS
services. No parallel presence/index list, no per-row allocation.
GCC/Clang use a nonzero native trailing-bit index; portable narrowing is
the fallback. Standalone native Windows/macOS remain unverified.

Requested presence storage is now `8 * ceil(schema_count / 64)` bytes:
4096 → 512 B for 4096 schemas, 64 → 8 B for 64 schemas; the smallest
4-schema registry uses 8 rather than 4 B. On Cloud x86-64, `sizeof(Draft)`
remains 48 B / alignment 8; native payload and ECS requested bytes unchanged.
The bitmap is reset as one reusable allocation, not recreated per row.

Reproduce `veingine_ecsdb_draft_demo <schemas> <rows> <present>` in
standalone `examples/ecsdb` or root build. 100k actual rows, 3 paired
AB/BA GCC14 Release processes pinned CPU1, 3 timed/1 warm-up:
`snapshot_encode_drafts`, validated `snapshot_visit`, and the same visitor
with actual draft_spawn per row (pre-reserved storage, all native payloads
verified after timing; despawn between rounds). Median p50/p95:

| Catalog / reflected | Encode p50/p95 before → after (ms) | Visit p50/p95 before → after (ms) | Visit + spawn p50/p95 before → after (ms) |
|---|---:|---:|---:|
| 4 / 4 | 12.365→12.475 /14.096→13.860 | 30.119→30.056 /42.247→30.414 | 60.576→60.912 /65.901→61.919 |
| 64 / 4 | 26.097→11.973 /28.061→12.487 | 30.669→30.043 /35.763→37.776 | 66.208→58.641 /69.431→59.455 |
| 256 / 32 | 151.544→89.011 /154.514→93.360 | 224.382→223.324 /230.871→256.464 | 507.670→465.304 /558.497→515.810 |
| 1024 / 4 | 286.637→13.972 /286.817→16.612 | 31.233→31.572 /34.396→31.966 | 146.830→67.786 /160.418→70.928 |
| 4096 / 4 | 1014.148→16.958 /1018.473→17.206 | 36.341→31.941 /36.875→32.394 | 391.119→74.112 /421.185→74.652 |
| 64 / 63 | 174.767→181.881 /198.366→187.959 | 424.579→457.008 /448.185→478.764 | 904.124→940.642 /977.750→971.886 |

Exact sizes, digests, decoded row contents and world allocation bytes agree.
4096 / 4: 6,000,040 wire B, digest 8146ba0ddd4cb190, 6,509,864 ECS B.
Almost full composition has measured p50 regressions (~4/8/4%), and
256 / 32 visit p95 is higher; no general decode speedup claim. Separate
V262 vs V263 live snapshot comparisons at 4/64/4096 schemas and dense
64/63 retained exact data/digests and no median p50 regression.
Real game FPS, WAN throughput and hardware cache counters were not measured.

## Authored component diagnostics

`draft_read_lua`, `draft_add`, `draft_property`, `draft_reserve_with` and
the `draft_spawn*` functions accept an optional caller-owned `DraftDiagnostic*`.
Existing call sites can omit it. Each call resets the diagnostic on success.
Failure reports a stable `DraftError`, relevant component and field when
known, and the original ECS status for runtime/capacity failures. For example,
an unknown key may produce
`unknown field component=motion field=acceleraton`.
Wrong Lua types, invalid numeric/text values and whole-component native
invariants are distinct errors; required-component default failures identify
the particular required component. Native field editing still permits an
intermediate draft violating cross-field invariants until validation/spawn.

Diagnostics copy only bounded, sanitized key excerpts (95 characters plus
NUL per key); arbitrary authored values or Lua pointers are never retained.
Truncation is indicated explicitly. `draft_diagnostic_format` writes into the
caller's buffer and returns false if the formatted message will not fit.
The Lua parser still restores the original stack and resets the entire draft
on invalid input. Native property failure leaves previously authored fields
unchanged; spawn/reserve preserve their existing atomic entity guarantees.
Veinbash's actual prefab and map-instance loaders propagate the diagnostic
via the existing protected Lua error path with the prefab/instance context.
No runtime reflection lookup, allocation or string formatting is added to
ECS iteration; diagnostics are for authoring, validation and developer APIs.

## Trusted native C ABI (v1)

`veingine/ecsdb/native_api.h` is a C11-compatible, same-process function
table. Native modules implement a versioned `vng_native_module_v1` with
`attach`, `tick`, and `detach`. The C++ owner opens a `NativeSession`
with `native_session_open` on a bound ECSDB registry. Version, exact table
size, required and granted capability flags, and all callbacks are checked
before attach. It copies the module table, but borrows the registry, world,
user state and native executable code; those outlive the session. The
creating thread must likewise remain alive until owner-thread close. Native
owner checks use the same platform ThreadId API as LuaJIT and AssetServer. A host
can stamp a live existing entity with `native_session_entity`. The
`vng_entity` handle carries session identity, index and generation, and
is rejected if stale or from another session. Session identity never
wraps; it is not a network ID. Host and module must run in the same process
and architecture.

Use a non-parallel, exclusive owner-thread system in the existing Schedule
Fixed phase (the native test runs the actual Loop/Schedule). The function
table is available only within the synchronous callback, not asynchronously
or after destruction. Attach and detach may inspect metadata or prepare
drafts but cannot mutate the live world. A granted capability is a check
on the provided API, **not a security sandbox**; arbitrary trusted native
code can do anything its process permits. Never pass network-provided
machine code to this API or treat capability flags as remote authorization.

API features:

- Resolve a stable component key once to a registry index and wire size.
- Prepare an existing ECSDB draft with component keys and textual
  properties; spawn actual ECS membership including required components.
- Read a component's existing canonical portable wire payload (exact
  length, no native padding); tags have zero-byte payload.
- Edit an existing reflected property by staging the complete native
  value, using the same schema conversion and validator, and publishing
  only after validation. Unreflected bytes are retained. The host can
  grant read, compose, write, and despawn separately.
- Get the last bounded diagnostic without exposing internal pointers;
  bad owner/phase, disallowed operations and stale identities fail closed.
- The owner allocates a reusable draft only if composition is granted
  and a largest-component aligned value workspace only if property writes
  are granted. The bridge adds no per-entity storage or per-tick allocations;
  the existing textual schema conversion may allocate locale state.
  Reflection-based authoring is not a substitute for native dense ECS
  systems in a performance-critical 100k-entity loop.

Attach failure never publishes a session or live world mutation through
the bridge; a trusted callback is responsible for rolling back its own
resources. Tick failure faults the session and prevents replay; individually
successful operations in the tick are already committed, **not** rolled
back globally. Close calls detach exactly once for a successful attach,
then releases its workspace; no access after close. To reload, close and
open a new session explicitly. The statically linked entry still borrows its
caller-owned code and state.

### Native composition queries (ABI v2)

For a new module, set `vng_native_module_v1.version = VNG_ECSDB_ABI_V2`
and keep the exact existing descriptor size and callback signatures. Request
`VNG_ECSDB_READ | VNG_ECSDB_QUERY`; both must be granted by the owner.
The **plugin descriptor ABI is still v1**, including the exported plugin
entry point. A V1 module receives the original table with version 1 and
`sizeof(vng_ecsdb_api_v1)`; a V2 module receives the base subobject of
`vng_ecsdb_api_v2` with version 2 and its exact larger size. Use
`vng_ecsdb_api_as_v2(api)` to check before accessing the extension. Never
cast an unnegotiated V1 table. V2 without the explicit QUERY grant cannot use
the query. The original C and .NET V1 consumers need no source or binary
changes.

The query traverses **actual ECS composition**, not a second catalog of
entities. Required/excluded arrays contain the registry indices returned
by `component_find`, in any order. The bridge translates to native IDs,
sorts in a reusable session-owned array, and rejects duplicate/unknown/
overlapping terms before any delivery. There is no 32/64-component bitmask
limit. Empty required/excluded lists select all live entities, including
an empty archetype. Required components, dense/sparse storage and tags use
the ordinary ECS query semantics. A caller may omit the projection with
`VNG_ECSDB_NO_PROJECTION` or project one required component into tightly
packed canonical schema-wire rows. The projection uses the same
`registry_wire_encode` codec as `entity_read`, not raw native bytes or
another serializer. A tag has zero-byte rows. Additional components can
be inspected using the original `entity_read` inside the visitor.

For example, this plain C11 helper counts live instances of a caller-selected
registered component, without heap allocation or knowledge of its fields:

```c
#include "veingine/ecsdb/native_api.h"

static vng_status count_rows(void *user, const vng_entity *entities,
                             const void *wire, uint32_t count,
                             uint64_t row_bytes) {
    (void)entities; (void)wire; (void)row_bytes;
    *(uint64_t *)user += count;
    return VNG_OK;
}

static vng_status count_component(const vng_ecsdb_api_v1 *api,
                                  const char *component, uint64_t *total) {
    const vng_ecsdb_api_v2 *v2 = vng_ecsdb_api_as_v2(api);
    if (!v2 || !total) return VNG_INVALID;

    uint32_t index;
    uint64_t wire_size;
    vng_status status = api->component_find(api->context, component,
                                            &index, &wire_size);
    if (status != VNG_OK) return status;

    vng_entity rows[64];
    vng_query_v2 query = {
        .required = &index, .required_count = 1,
        .projection = VNG_ECSDB_NO_PROJECTION,
        .capacity = 64, .entities = rows
    };
    uint64_t result = 0;
    status = v2->query(api->context, &query, count_rows, &result);
    if (status == VNG_OK) *total = result;
    return status;
}
```

For a projected query, choose a required index as `projection`, supply
exclusive caller-owned `wire` storage of at least `capacity * wire_size`
bytes (checked for overflow), and consume `row_bytes` from the visitor.
The entity array and wire scratch must be valid, aligned where applicable,
nonoverlapping, and live throughout the call. For a zero-byte/no projection,
pass null/zero wire storage. The visitor receives at most the chosen capacity
of session-qualified handles and portable rows at a time. Small native
sparse/archetype batches are coalesced into complete caller-sized chunks;
only the final remainder may be shorter. The data are overwritten on the next
delivery. Copy any handle or wire value that must survive a callback, and
validate the handle normally after structural changes.

Each query is synchronous: the exclusive owner acquires the ECS read
barrier, rejects nested queries and host/session reentry on this thread,
allows metadata and normal read operations, but not draft or live-world
mutation through the API. The ECS barrier also rejects mutable component
and batch-column access and existing-value writes. Releasing an ordinary
structural barrier cannot release the read barrier; neither kind of
preexisting barrier is stolen. The read barrier is released on completion,
early stop, invalid data and caught C++ exceptions. A previously acquired
raw writable pointer must not be used during this exclusive phase. `VNG_QUERY_STOP` is an explicit early-stop result; a visitor
error aborts with a bounded diagnostic. Invalid filters/buffers never
deliver a batch; an invalid native component fails encoding before delivery
of that batch. Prior observed batches and caller scratch are not rolled
back, and an undelivered batch is not valid output. This is a trusted,
exclusive same-process read phase, not a sandbox or transactional world
snapshot. Native code must not use other raw pointers, threads or network
inputs to circumvent the authority contract.

The internal query kernel is independent of NativeSession lifecycle and
diagnostics. It owns filter mapping, traversal, read-phase entry/exit and
canonical projection; the native bridge keeps the existing V1/V2 ABI and
capability checks. Future language adapters must supply protected callbacks
that cannot bypass kernel cleanup by a nonlocal exit, plus explicit bounded
scratch and work budgets. The restricted Lua adapter below uses this kernel.

No per-query or per-entity heap allocation is introduced by this bridge:
the owner allocates filter scratch only for a grant of QUERY (one native
component ID per registry entry); output scratch is chosen and owned by
the caller. The C11 fixture in `modules/ecsdb/tests/native_query_fixture.c`
and C++ test in `native_query_test.cpp` exercise mixed archetypes, sparse
projections, 70 required types, optional projection, real shared modules,
bounds, stop/failure, foreign session and actual fixed schedule. The C#
declarations `ApiV2` and `QuerySpec` are in
`modules/ecsdb/bindings/csharp/NativeAbi.cs`, with real .NET
`UnmanagedCallersOnly` consumer in `tests/managed/Fixture.cs`. A projected
V2 query has one portable component column; V3 below supports multiple
columns. Scheduling query-backed writes remains a separate extension. All
network validation and authorization remain outside this trusted ABI.

### Multi-component selected-field queries (ABI v3)

Use `vng_native_module_v1.version = VNG_ECSDB_ABI_V3`, with the unchanged
descriptor size/export and callback signatures. Request
`READ | QUERY | PROJECT`; the host must grant all three to call
`query_projected`. V1 and V2 receive their **exact unchanged version and
table size**. V3 exposes the complete V2 prefix and two additional callbacks;
check `vng_ecsdb_api_as_v3` (or version and exact sizeof in C#). V3 can
call its V2 prefix's query; the V2 helper intentionally accepts only v2.
`field_find` is a READ metadata operation: component index + reflected
field key gives stable descriptor ordinal and canonical field wire width.
It never returns an unreflected field or native layout offset.

The request `vng_query_v3` has the same required/excluded filters and
caller-owned entity/wire buffers as V2, plus `projections` and
`projection_count`. Each `vng_query_projection_v3` identifies a required
component by stable registry index, and an optional field-ordinal array.

- List unique projected components in **strictly increasing registry index**
  order. Required/excluded filters themselves can still be unsorted.
- NULL/0 fields means the whole component (including tag with zero bytes).
  Otherwise select strictly increasing unique reflected ordinals. The
  component's wire bytes follow that canonical field order. No native
  padding or native layout data is serialized.
- A row is the concatenation of the projected component payloads in the
  declared order. The visitor stride is the sum of canonical widths; use
  `component_find` for full component widths and `field_find` for selected
  widths. NULL/0 wire storage for an identity-only or all-tag projection.
- The host copies filter terms, projection descriptors and selected ordinals
  into reusable session-owned storage before entering the exclusive ECS read
  phase. Projection scratch grows only to actual requested column/field counts;
  V1/V2 or ungranted sessions allocate none of that storage. The visitor
  receives the same synchronous borrowed batch, status and early-stop
  semantics as V2. Nothing changes the underlying ECS.
- Selected fields use the same schema scalar/text encoding (canonical
  little-endian, fixed-width text zero padding). Without a custom validator,
  unrelated unselected primitive values need not be inspected; invalid
  selected values fail encoding. When a schema has a domain validator,
  the full reflected value is validated before invoking it, ensuring its
  original invariant and assumptions are not bypassed. A failed component
  never delivers its batch; previously observed batches are not rolled back.

C11 and C# examples: `modules/ecsdb/tests/projection_fixture.c` and
`tests/managed/Fixture.cs` (ProjectedEntry). Native examples use explicit
field metadata such as `field_find(context, component, "value", &ordinal,
&bytes)`, choose sorted descriptors, then use
`query_projected(context, &spec, visitor, user)`. C# declarations have the
same exact ABI layout in `bindings/csharp/NativeAbi.cs` (`ApiV3`,
`QueryProjectionV3`, `QuerySpecV3`). V198 tested actual C11 static/DSO and
CLR V3, and loaded **unmodified V197 C/C++ DSOs and the prior managed DLL**
on the new host. The V2 single-full/identity hot path is retained within the
shared traversal.

This is a trusted host capability grant for projected access, not
per-component permission enforcement or a network sandbox. Lua's existing
V196 single-column query remains supported; V199 adds scoped multi-column Lua
with explicit host component/field grants and adaptive scratch below.

### Scoped projected LuaJIT queries (V199)

The legacy `lua_query_bind` remains unchanged in semantics. The explicit
`lua_query_bind_scoped` uses the common V3 projection kernel and native
Schema codec. The host chooses each allowed presence-filter component, and
whether all its fields or an explicit field-key list may be projected.
The required scope component must be granted and explicitly included in
every required filter, even when returning identities only. For a real
authority boundary, host-owned membership must be maintained externally;
this is not automatic network/fog authorization.

```cpp
// Example metadata; the host supplies the actual schema keys and grants.
const char *const fields[] = {"value", "name"};
const veingine::ecsdb::LuaQueryGrant grants[] = {
    {"visible", nullptr, 0, false}, // presence/filter only
    {"score", fields, 2, false},   // explicit projected fields
    {"mark", nullptr, 0, true}     // presence + entire reflected component
};
const veingine::ecsdb::LuaQueryScope scope{grants, 3, "visible", 2, 3};
// Same VM, db, limits, empty binding and explicit revocation as the legacy API.
auto status = veingine::ecsdb::lua_query_bind_scoped(vm, "query", db,
    limits, scope, &binding, error, error_capacity);
```

```lua
local count, stopped = query(
    {"visible", "score", "mark"}, nil,
    {score = {"value", "name"}, mark = true},
    function(n, entity, field)
        for i = 1, n do
            local index, generation = entity(i)
            local score = field(i, "score", "value")
            local name = field(i, "score", "name")
        end
    end)
```

- Projection nil gives identities within the mandatory scope. A plain map
  uses component keys; true selects the full reflected row (only an all-fields
  grant permits this), otherwise a nonempty dense array of field keys requests
  the chosen fields. Unknown, ungranted, duplicate, malformed or non-required
  projections are refused. Filter terms themselves must be granted. A
  field-only grant never implies whole-component projection, even if its list
  contains every reflected field.
- Grant metadata is copied into VM-owned userdata at binding. Scoped plans
  and field ordinal arrays fit caller-chosen max_columns/max_fields.
  Row width is computed from actual selected properties, not the largest
  registry component. Available scratch determines effective batch capacity;
  a too-wide row fails before a visitor or lock. Adaptive wire cache grows
  only for a larger requested batch and is pinned by the native closure.
  Initial allocated_bytes excludes growing wire storage, both count toward
  max_scratch_bytes for reachable scratch. Unreachable Lua allocations remain
  counted by the VM allocator until collection. No per-row native allocation.
- Selected field access uses shared canonical field decoding, with exact
  decimal strings for i64/u64, no native pointer or unreflected field.
  Work metering includes full native-domain-validator width even when only
  a subset is projected. Existing protected delivery, instruction/memory
  limits, epochs and explicit revocation apply unchanged. Lua-local effects
  are not rolled back; ECS query is read-only. No network-provided executable
  code or automatic server authority is implied. After an allocation failure,
  the read lock has already been released, but the VM may still be near its
  memory limit. A trusted host may collect garbage before retrying; failure
  does not guarantee immediate available memory.

### Restricted LuaJIT runtime queries

Include `veingine/ecsdb/lua_query.hpp`. The application explicitly grants a
restricted owner-thread VM read-only access to one immutable ECSDB registry
while the underlying world remains exclusive to that owner. The function name
and limits are supplied by the host, not hardcoded into engine/game scripts.
No extra component catalog or alternate serialization is constructed.

```cpp
// vm, db, limits and diagnostics are the application's own values.
veingine::ecsdb::LuaQueryBinding binding{};
auto status = veingine::ecsdb::lua_query_bind(vm, "query", db,
    limits, &binding, error, error_capacity);
// Before destroying db/world or replacing its registry, revoke explicitly.
// Check the return status; a failed revoke cannot authorize destruction.
status = veingine::ecsdb::lua_query_revoke(vm, &binding, error, error_capacity);
```

Bind before loading ScriptInstance callback assets. Restricted assets see a
snapshot of host globals at load time. The native closure capability cannot be
modified from Lua; a script can replace its own global variable but cannot
alter the host binding or its revocation token.

```lua
local count, stopped = query({"score", "tag"}, {"blocked"}, "score",
    function(n, entity, field)
        for i = 1, n do
            local index, generation = entity(i)
            local value = field(i, "value")
            -- consume current batch only
        end
        return true -- nil/true continue; false stops after this batch
    end)
```

- Required/excluded keys are dense plain arrays (or nil); duplicate and unknown
  keys fail. Projection is nil (identities only), or one required schema
  including a zero-byte tag. All keys and values come from the actual shared
  registry, actual sparse/archetype compositions and canonical wire encoding.
- Accessors use 1-based row indices: entity returns two exact u32 Lua numbers,
  not a capability or pointer; field supports only a reflected key.
  f32/f64/i32/u32 become numbers, boolean becomes boolean, text becomes a
  string, i64/u64 become canonical exact decimal strings to preserve all bits.
  Unreflected data is never exposed. Accessors are invalid after the callback,
  even during a later batch or after revocation. No raw native pointers escape.
- Calling a nested query or attempting structural/component writes inside
  the query fails. The application must schedule the ScriptSystem as an
  exclusive owner-thread system and never hand a raw mutable native pointer
  to untrusted Lua. This is a read capability for a trusted host-chosen local
  world, not a network authorization or automatic sandbox for native code.
- `LuaQueryLimits` specifies maximum batch rows, total scanned result rows
  admitted for encoding, and scratch bytes. Scratch is one aligned userdata
  allocation counted by the VM allocator, with registry-sized filter/workspace,
  bounded identity/wire buffers and one decoded row. Each batch generates
  ephemeral Lua closures; no new native per-row allocation occurs. Retained
  stale closures are subject to the same VM memory cap.
- Explicit native work is charged before scanning filter tables (including
  deleted slots, conservatively bounded by live VM allocation), mapping filters,
  traversing at most live entity and configured archetype candidates, with
  a conservative component lookup depth allowance (even
  with no matches), encoding each row, and resolving/decoding/copying fields.
  This conservative logical work budget is not a wall-clock deadline. Trusted
  descriptor validators must remain pure and bounded. Instruction and memory
  budgets still apply, including within a visitor.
- Visitor errors, instruction/native-work exhaustion and Lua allocation failure
  propagate through a protected call *after* releasing the ECS read lock.
  A result-row limit may fail after earlier complete batches have been observed;
  no ECS writes occur and Lua-side effects are not rolled back. The callback
  may stop early without exceeding the row limit. A host should stage any
  commands outside a query and only commit them after the complete successful
  outer script call.
- The caller owns a zero-initialized `LuaQueryBinding`. It owns one private
  reference; do not copy it or release the reference directly. Revoke before
  destroying the database/world. Revocation removes the global only if it still contains the original
  closure, enabling same-name rebind without overwriting a script replacement.
  Old Lua closures then fail without touching freed data. The VM owns the userdata until the last retaining closure is
  collected. Alternatively destroy the VM first, with its borrowed db still
  alive, and discard that binding. Do not mix owner/world lifetimes.

The current binding supports one projection, synchronous reads and no write-back.
Scratch is provisioned for the largest reflected row in the bound registry;
a wide registry may require a smaller batch or a later adaptive layout.
Do not bind an authoritative multiplayer world to network-provided scripts.
Per-component query grants/interest filtering belong to a future explicit
host authorization layer, not a feature claimed by this local adapter.
Multi-column projection, selected-field fast paths, and convenient
language-specific query syntax remain follow-up work. A benchmark mode of the
actual `veingine_ecsdb_lua_query_test` reads and validates projected values
from a real ECS world; it is not a whole-game frame.

## Explicit trusted shared-library loading

`native_session_open_library` uses the same `NativeSession` and canonical
ECSDB ABI, with an explicit caller-selected absolute shared-library path.
`veingine/ecsdb/native_plugin.h` is self-contained C11 and defines the library
ABI version, exact descriptor size, embedded `vng_native_module_v1`, create
and destroy callbacks, and required exported C-linkage symbol
`veingine_native_plugin_v1` (use `VNG_NATIVE_PLUGIN_EXPORT`). The C++ host
never needs to know the plugin's private state layout. Configuration is an
opaque byte span borrowed by create only, not a save/network format. It can
be empty. Create transfers one private state only on success; failed create
cleans up its own partial state. Destroy runs exactly once after every
successful create, even if session construction or attach later fails.

The library is loaded on the calling thread, with explicit path (native
filesystem bytes on POSIX, UTF-8 absolute drive path on Windows). The loader
checks a regular file before load, exact library and module versions/sizes,
callbacks and granted capabilities before create. POSIX uses local/eager
symbol loading; the Windows backend uses safe DLL dependency search flags.
Neither platform mechanism is a code sandbox: library initialization can
execute before a descriptor is queried, and trusted dependencies execute too.
Do not auto-load machine code from data packs, mods downloaded from peers,
untrusted paths or network RPC. The regular-file check is not path confinement.
An application must explicitly decide which local plugin code it trusts.

The same owner-thread session owns the successful plugin state and loader
reference. Close runs detach, changes phase to deny reentry/API access,
destroys state, releases the library reference, and releases host workspace.
Failed attach does not detach but still destroys/unloads while session API
memory is valid and disabled. A C++ callback is required not to throw across
the ABI; defensive exception handling finishes unwinding before unloading
code (even an exception destructor can reside in that library). A valid
owner-thread close consumes the session even if cleanup reports an error.
If another session or the OS retains a library, releasing our reference may
not physically unload it; do not rely on unloading for resetting global state.
Plugin threads and asynchronous API use after callbacks are unsupported;
plugins must stop their own threads before destruction. No per-tick library
lookup, bridge allocation or extra entity representation is introduced.

The Linux backend is verified with actual separately compiled C11 and C++
shared modules, including wrong entry/version/size/capabilities, owner and
reentry rejection, failed lifecycle operations, simultaneous references,
unload/reopen and canonical ECS operations. The macOS POSIX path and Windows
loader backend are provided but their native runtimes are not yet verified;
other engine portability blockers remain. ABI compatibility beyond same-process
v1 is not promised.

A real C11 shared counter plugin and independently linked C++ host are in
`examples/native_script`. The host queries the actual ECS counter; it does
not know or link the plugin state. On Linux:

```sh
cmake -S examples/native_script -B out/native-script -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/native-script -j1
ctest --test-dir out/native-script -N
ctest --test-dir out/native-script --output-on-failure
./out/native-script/veingine_native_script_demo --plugin "$PWD/out/native-script/libveingine_native_counter.so" --ticks 10000
```

CTest passes the exact generated library path on each supported build platform.

### Managed C# scripts

Optional `veingine/ecsdb/managed.hpp` hosts the official framework-dependent
.NET runtime directly in the engine process. It is not a subprocess, a second
ECS or a managed serialization implementation. A caller supplies absolute
local hostfxr, runtimeconfig and assembly paths, an assembly-qualified type
and a public static method tagged `UnmanagedCallersOnly` with Cdecl. Its
signature is `(Plugin* descriptor, uint capacity) -> uint status` and it fills
the existing native plugin descriptor. `bindings/csharp/NativeAbi.cs` declares
the C ABI layouts; **game component fields and wire formats remain solely in
Schema/ECSDB**, not in this binding. The actual tests verify both table-size
checks and native canonical reads, writes, required components and lifecycle.

The host uses the shared native process-lifetime mutex for cold hostfxr
initialization and delegate/method resolution. Acquire errors return before
initializing the runtime; an impossible admitted release error diagnoses
and stops before continuing. Managed plugin entry and ECS callbacks run
outside that lock on their own creating threads.

The host uses the official `hostfxr.h` and `coreclr_delegates.h`, initializes
from the explicit config, obtains `load_assembly_and_get_function_pointer`,
closes the host context and resolves the managed method. A single hostfxr
loader reference stays resident for process lifetime alongside CoreCLR. Future
sessions must use that same hostfxr; incompatible runtime configurations and
different runtime properties are rejected, not silently switched. Cold host
operations are serialized. Do not reenter hosting during assembly initialization.
The normal native session owns the created script state, runs on its owner
thread, checks the same capabilities and handles, and destroys it exactly once.
Closing a session does **not** unload the CLR or the assembly or reset static
managed state (use separate processes when that is required). Managed callbacks
must catch exceptions and return an ABI status; no exception may cross languages.
Trusted local C# code can access the host process just like native C++ code;
it is not a network sandbox or an automatic externally downloaded mod loader.

The normal build still requires no .NET SDK, headers or runtime: enable the
optional source with `VEINGINE_DOTNET_HOST_INCLUDE`, and for the real C# tests
and examples additionally set `VEINGINE_DOTNET_EXECUTABLE` and
`VEINGINE_DOTNET_HOSTFXR` to explicit installed SDK/runtime locations. The
example uses .NET 10, packages no external NuGet dependencies, and builds its
outputs outside the source directory. Obtain matching host headers from the
installed SDK (the `Microsoft.NETCore.App.Host.<rid>` pack).

Linux example (set these three environment variables to actual absolute installed
paths; no engine-specific runtime installation or implicit dependency download):

```sh
cmake -S examples/native_script -B out/managed-script -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DVEINGINE_DOTNET_HOST_INCLUDE="$VNG_DOTNET_HOST_INCLUDE" \
  -DVEINGINE_DOTNET_EXECUTABLE="$VNG_DOTNET_EXECUTABLE" \
  -DVEINGINE_DOTNET_HOSTFXR="$VNG_DOTNET_HOSTFXR"
cmake --build out/managed-script -j1
ctest --test-dir out/managed-script -N
ctest --test-dir out/managed-script -R '^veingine_(native|managed)_script_demo$' --output-on-failure
./out/managed-script/veingine_native_script_demo \
  --hostfxr "$VNG_DOTNET_HOSTFXR" \
  --runtime-config "$PWD/out/managed-script/managed-counter/Veingine.ManagedCounter.runtimeconfig.json" \
  --assembly "$PWD/out/managed-script/managed-counter/Veingine.ManagedCounter.dll" --ticks 10000
```

The same host queries the actual ECS counter for C11 and C#; the managed demo
uses stack buffers, an opaque per-session state, and no per-tick hostfxr lookup.
The Linux x86-64 path is tested with the actual .NET SDK 10.0.405/runtime
10.0.16; Windows/macOS managed runtime and arbitrary language bindings are
not yet certified. Official API reference:
[Microsoft native hosting](https://learn.microsoft.com/en-us/dotnet/core/tutorials/netcore-hosting)
and [UnmanagedCallersOnly](https://learn.microsoft.com/en-us/dotnet/api/system.runtime.interopservices.unmanagedcallersonlyattribute?view=net-10.0).

V197 revalidated the same official SDK and runtime on the current V196
implementation, not a mock CLR. The download was checked against Microsoft's
[published 10.0 release metadata](https://dotnetcli.blob.core.windows.net/dotnet/release-metadata/10.0/releases.json)
for SDK 10.0.405 Linux x64 (SHA-512
`04194d97c08e371b9a91fa0617ad23dc6b228d3f7c776201c01af1433d569f95f3f30c88c6617c3bbc70f54eb8b4c4333a8b02bdb3ec80fb684dce54e2a37da5`).
Standalone ECSDB Werror 8/8, actual native and managed examples 2/2,
one million managed ticks produce exactly one million ECS counter increments.
No project or system-wide SDK installation is required. In a read-only Cloud
home, use process-local writable `HOME`, `DOTNET_CLI_HOME`,
`XDG_RUNTIME_DIR`, `XDG_DATA_HOME`, `XDG_CONFIG_HOME` and
`XDG_CACHE_HOME` for .NET first-run migrations. Keep NuGet package sources
empty as in the fixture; no dependencies are fetched on build.

The real managed query benchmark (`veingine_ecsdb_managed_test ... --scale`)
validates 100,000 rows of the actual one-u32-field schema: 4 runs × 30 scans
plus warmup per mode. Median of run p50s, projected/per-entity: dense
1.275/4.204 ms; mixed sparse 2.667/4.943 ms, exact sum 4,999,545. The
ECS allocation remains 4,001,924 bytes and the batch scratch 2,560 bytes.
This measures the common native query kernel through actual CLR callbacks;
it does not measure total gameplay or directly compare with the eight-field
Lua benchmark. No claim of CLR-wide zero allocation, cross-platform runtime
or sandboxing.


### Asset reference resolution

The portable data path remains the existing typed property in the component
schema (`asset:KIND` text plus a separately declared variant when needed).
Lua authoring, ECSDB and its wire representation do not serialize native
AssetServer type IDs, server ownership tokens, generations or handles.
A native consumer supplies its own immutable kind catalog as described in
[Assets](assets.md); the schema resolves and validates a strong lease against
the same authored metadata, independent of the original ECS world or the
receiving component layout. The receiving native consumer can then bind only
a matching ready asset. This is a shared native resolution API, not an
automatic Lua/C#/network asset download or scripting-host binding.

### Live entity asset references

`veingine/ecsdb/asset_reference.hpp` resolves a typed path through the existing
database index and property index on a live entity. It uses the registry's
actual native ComponentBinding and the shared schema resolver; no caller-side
path extraction or local layout guessing is necessary. A catalog-only database
has no entity storage and is rejected. Unassigned/absent component, stale
entity, invalid property/layout, pending, changed path and loader error are
distinct outcomes. No mutation of the reflected entity or wire format occurs.
The variant remains an explicit consumer input (for example an authored
variant field or a renderer configuration); the exact selected variant is
checked when accepting a ready lease. The caller controls native publication
and release. World-local ECS handles must be used with their own database.

### Authored 2D sprite and animation composition

The actual renderer2d `Sprite2D` and animation `AtlasPlayer` now have
owner-supplied reflection descriptors sharing their native registration
storage definitions. Sparse `SpriteTextureSource` / `AtlasSource` specify
typed paths plus explicit variants; the dense sprite/player contain no
duplicated authored paths. Lua, native and wire paths use one registry:
source fields, sprite geometry/tint/blend/order and player controls/phase
are portable; the GPU texture handle, atlas handle, sampled frame and
revision are reconstructed locally. The receiving native caller resolves
both resources through its own catalog and publishes only a validated
ready pair (or a static texture alone). This extends the schemas for new
compositions without changing the existing ECSDB wire format or old
registry signatures. It does not expose a new asset download command or an
automatic Lua/C# host binding.

### Authored skeletal animation composition

`rig_source` (path + variant) and `animation_player` (time, clip, rate,
loop, playing) are actual sparse/dense native ECS component descriptors, not
a parallel serialization structure. Runtime rig handles, sample indices,
revision and the derived SkinRenderer are deliberately excluded from wire.
The same field can resolve the native CPU rig and GPU palette through two
catalogs on the receiving AssetServer. The native caller stages and checks
the mesh layout, source fingerprint and both leases before publishing the
runtime pair. CPU-only consumers use the same source and player schema.
See [Scene](scene.md) for a Lua example and reload/lifecycle constraints.
