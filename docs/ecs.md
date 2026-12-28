# Hybrid ECS: sparse sets + archetype tables

Independent module: `modules/ecs`, target `veingine::ecs`. Pure C-style
C++20, POD byte storage, no gameplay dependencies. A single owner thread
operates a world. No component inheritance, virtual dispatch, or semantic
component types.

## Storage and lifetime

- A world has explicit entity, component and archetype capacities. Component
  IDs are `uint32_t`; signatures are sorted arrays of actual component IDs,
  not machine-word bitsets. `max_components` is a caller-selected nonzero
  upper bound; registry storage grows geometrically with registration, not
  with the configured capacity. The practical limits are memory and the
  configured counts, not 64 types. An empty archetype consumes one slot.
- Generational `EcsEntity{index,generation}` handles are world-local. Despawn
  invalidates the handle; slot reuse increments generation; an exhausted
  generation retires the slot instead of wrapping. Do not mix handles across
  worlds or use any ECS handles/views after destruction.
- Component registration accepts byte size, power-of-two alignment and
  archetype/sparse storage choice. Zero-sized tags require alignment 1.
  Components are trivially copyable POD; no constructors/destructors are run.
  Strides are size rounded up to alignment. Data starts zeroed on spawn/add
  unless caller supplies initial bytes or a required-component default. Input and output buffers must be owned
  by the caller, not borrowed from ECS storage during structural mutation.
- Archetype tables are dense SoA arrays of entities and per-component
  columns. Each table stores only its actual component IDs and column pointers;
  a signature hash indexes tables, with full equality on hash collisions.
  A 12-byte slot-to-location record (generation/table/row) maps each live
  entity to its current table/row; dead slots reuse row as free-list next. Changing an archetype
  component migrates only one row, preserving common components, and
  swap-removes the source row while repairing its moved entity location.
- Each sparse component has its own dense entity array, aligned dense value
  array and sparse entity-index-to-row map. A pool of up to four live members
  uses its existing dense handle list (bounded scan, no duplicated index).
  A fifth live member or explicit nonempty index-range reservation promotes it
  to a lazy 4 KiB paged map (the last page is sized to the remaining indices).
  Promotion stages existing handle-to-row entries before publication.
  Unused and never-promoted small pools allocate no map directory or pages. Adding/removing it does not migrate the entity's table unless insertion also requires archetype components. Swap-remove repairs the sparse map. Despawn visits only currently
  populated sparse pools; sparse membership validates generation directly in
  the dense pool. Tags have no value
  allocation; `ecs_has` still reports membership.
- Archetype signatures and allocated capacity are retained when empty;
  reserve before hot loops. Table growth allocates complete replacement
  storage before publication. Failed operations never publish partial entities or component membership. A multi-storage preflight may retain successfully prepared capacity and invalidate borrowed columns/query versions even if a later allocation fails. Adding/removing table
  components can fail if it would create another archetype beyond the cap.
  Dense reserves and sparse index-page reserves are independent:
  `ecs_reserve_sparse` reserves dense rows; `ecs_reserve_sparse_range` commits
  pages for a specified entity-index range. Reserve both to guarantee no
  allocation when inserting into that range within the dense capacity. Pages
  and capacities are retained for reuse until world destruction; a paged pool
  never demotes when membership shrinks. A paged pool has a directory of one
  pointer per 1024 possible entities and 4 bytes per index in touched pages
  (not per configured entity). Range reservation is atomic, including when
  promoting a populated small pool with existing rows outside that range. `ecs_stats` reports
  requested allocations, excluding allocator overhead and caller buffers.

## Required components

Inspired by [Bevy required components](https://docs.rs/bevy/latest/bevy/prelude/trait.Component.html).
Register dependencies with `ecs_require(world, requiring, required, default_bytes)`
during module initialization, before the requiring component has ever been
inserted (including indirectly). The optional default bytes are copied at
registration; null means zero and tags have no bytes. For example:

```cpp
Transform transform_default{ /* actual caller-defined data */ };
EcsStatus status = ecs_require(world, mesh_renderer, transform_id, &transform_default);
// Adding mesh_renderer adds Transform too if absent; existing Transform survives.
```

IDs are ordinary component IDs. Both archetype and sparse dependencies work,
including transitive dependencies across either storage. Explicitly requested
components and existing values win. Defaults for missing components use
shortest dependency path first; equal-depth ties use ascending root IDs and
edge registration order. Duplicate direct edges return ECS_EXISTS, cycles
(including self edges) return ECS_INVALID, and late registration returns
ECS_LIMIT. No recursion. This is insertion-time behavior: removing a requester
does not remove dependencies, and explicitly removing a dependency is legal.
No arbitrary constructor callbacks or destructor ownership are implied. The optional
`EcsInitialCheck` used by `ecs_reserve_values` and `ecs_spawn_many_values`
runs once for each explicit/resolved initial value before table/sparse
reservation and publication. A false result or C++ exception returns
`ECS_INVALID` without publishing an entity or changing the caller's output
handles. Initial requirement traversal may prepare internal scratch; the
native callback itself must be pure and must not reenter/mutate the world.
The exception boundary uses the C++ runtime, not STL containers or a new
per-entity resource.

All missing components are prepared before publication; one final archetype
migration (not one per dependency), sparse membership committed after preflight.
Bulk spawn supports mixed explicit IDs and their dependency closure; reserve
prepares final archetype and dense sparse pools, while index pages can be
pre-reserved via ecs_reserve_sparse_range. A reusable lazily allocated
workspace tracks only touched IDs between traversals; simple existing
archetype-only spawn/add retains its original path. No dependency checks in
query iteration. Dependency metadata and copied values count in ecs_stats.

## API and queries

The C++ namespace is `veingine::ecs`. Include `world.hpp` for ownership, `entity.hpp` for entity lifecycle, `component.hpp` for component operations, and `query.hpp` for batch queries, all under `veingine/ecs/`.

```cpp
#include <veingine/ecs/world.hpp>
#include <veingine/ecs/entity.hpp>
#include <veingine/ecs/component.hpp>
#include <veingine/ecs/query.hpp>
using namespace veingine::ecs;

struct Position { float x, y, z; };
struct Velocity { float x, y, z; };
EcsWorld *w = ecs_create({10000, 32, 128});
EcsComponent p, v;
ecs_register(w, {sizeof(Position), alignof(Position), ECS_ARCHETYPE}, &p);
ecs_register(w, {sizeof(Velocity), alignof(Velocity), ECS_ARCHETYPE}, &v);
const EcsComponent ids[]{p, v}; // IDs returned in registration order.
const EcsTypes types{ids, 2};
ecs_reserve(w, types, 1000);
EcsEntity e{};
ecs_spawn(w, types, &e);
Velocity velocity{1, 0, 0};
ecs_set(w, e, v, &velocity);
EcsQuery q{};
if (ecs_query_begin(w, types, {}, &q) == ECS_OK) {
    EcsBatch batch{};
    while (ecs_query_next(&q, &batch) == ECS_OK) {
        size_t stride{};
        auto *positions = static_cast<Position *>(ecs_batch_column(&batch, p, &stride));
        // For this POD, stride == sizeof(Position).
        for (uint32_t i = 0; i < batch.count; ++i) positions[i].x += 1;
    }
}
ecs_destroy(w);
```

Production callers check all statuses. Reserve and `ecs_spawn_many` allow
bulk population of a table signature without per-entity allocations; values
are zeroed column-by-column rather than per row. `EcsTypes` accepts a pointer
and count, with sorted unique registered IDs; `{}` means empty. Unsorted,
duplicate, unregistered or contradictory filters are rejected. Spawn/reserve
copy signatures into new archetypes as needed. Query borrows the caller's
immutable filter arrays until iteration ends or the query becomes stale; they
must remain live. A query allocates no heap memory:

- Archetype-only matches return whole contiguous table batches.
- A pure query requiring exactly one sparse component without exclusions
  returns its contiguous dense sparse pool, including tag entity lists.
  Only that component's data column is directly available from the batch;
  use entity handles to look up other storage.
- For repeated reads of one optional sparse component against arbitrary
  entity handles, `ecs_sparse_read_begin` acquires an `EcsSparseReadView`
  (header `veingine/ecs/sparse_view.hpp`), then `ecs_sparse_read_at`
  reads the borrowed index and values with exact generational membership.
  A null `pages` pointer denotes a small or empty pool, not absence of
  membership. Use the accessor rather than interpreting its internal index.
  The C++ view layout is unchanged, but recompile native consumers of this
  inline header together with the static ECS library. ECSDB wire/ABI is
  unaffected. Empty pools short-circuit; zero-sized tags have no payload. The read
  declaration is checked at acquisition, with no mutable pointer or
  allocation. The borrow is valid only within the acquiring access scope
  and before structural/capacity mutation or world destruction, like raw
  dense columns. Do not retain across a mutation; acquire again. Existing
  permitted value changes are observed through the view. Invalid storage
  or undeclared access rejects acquisition and clears the output.
- Mixed required sparse queries iterate the smallest required sparse pool
  and test remaining components; the last table match is cached and the
  driver itself is not looked up again. V224 also reuses the two table-row
  cursor counters as checked/matched masks when a sparse pool drives it.
  The first 32 world-local table IDs have exact per-cursor predicate caching;
  larger IDs retain the last-table path. This is a bounded optimization,
  not an archetype/component limit, and adds no allocations or cursor bytes.
  V276 resolves up to two non-driver required sparse component IDs and up
  to two excluded sparse IDs once in the cursor; each cache is independent
  of total term-list length. More than two actual sparse predicates on
  either side fall back to its original exact list scan. No extra world
  storage, allocation or component-count limit, no new module dependency;
  the x86-64 native cursor grows from 72 to 88 bytes (rebuild C++ users).
  V281 omits an excluded sparse predicate from the resolved cursor cache
  only when its dense membership count is zero at admission. A new member
  necessarily changes the world structure version, so the existing cursor
  reports ECS_STALE rather than silently including it. Reserved index pages
  and formerly populated but now empty pools are treated identically. The
  original declared excluded type list remains intact for access checks and
  table matching, even when every exclusion is empty; a checked reader must
  still declare all of them. More than two nonempty excluded pools retain
  the exact previous fallback scan. No change to sparse-driver selection,
  singleton mixed-table batch shape or optional columns. Archetype-driven
  queries with only empty sparse exclusions can return entire matched runs
  without any per-row sparse membership tests. The native cursor remains
  88 bytes, no new world storage or allocation.
  Query admission, cursor version and checked access validation remain
  unchanged. Matching entities are singleton table
  batches. Excluded sparse-only filtering on archetype iteration returns
  contiguous runs of surviving rows. No temporary query arrays are allocated.
- `ecs_batch_column` checks the current version and validates span bounds
  and origin. It returns null for missing, zero-sized, noncontiguous or stale
  columns. For mixed singleton batches both table/sparse data can be fetched.

Any successful structural mutation, component registration or capacity change
invalidates all existing cursors, batches and borrowed pointers. Subsequent
query iteration reports `ECS_STALE`; set of an existing component changes no
structure. `ECS_END` is normal end-of-query. Query order is storage order and
may change after structural modifications; do not rely on stable order across
swap-remove. The module intentionally does not provide parallel mutations,
cross-world handle validation or component lifecycle callbacks. Native code must not hold or mutate a borrowed span
across a structural operation.

## Exclusive query read phase

`ecs_lock_read(world)` / `ecs_unlock_read(world)` establish the owner-only
read phase used by ECSDB native queries. Structural changes, mutable
`ecs_get`, `ecs_set`, and mutable batch-column access are rejected during
that phase. Const lookup and read-only columns remain available.
`ecs_lock_structure` is a distinct scheduling barrier that still permits
ordinary component writes; its unlock cannot release a read phase.
Do not use a raw mutable pointer obtained before locking. This is a
same-process contract, not isolation from arbitrary trusted native code.
Use the normal ECS query APIs and release the phase on every exit.

## Verification and performance

Standalone entry point:

```sh
cmake -S modules/ecs -B /tmp/veingine_ecs -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/veingine_ecs --parallel 1
ctest --test-dir /tmp/veingine_ecs --output-on-failure -j1
taskset -c 1 /tmp/veingine_ecs/veingine_ecs_test --benchmark
```

Tests cover aligned byte columns, zero-sized tags, handle reuse/staleness,
migration + sparse swap-remove, all storage caps and descriptor/overflow
rollback, query filter/column correctness and invalidation, 4096 registered
component IDs including a 129-column archetype, page boundaries, partial
last page, index reservation, live registry growth, and two 20,000-operation
randomized runs checked against an independent model (IDs 0–5 and IDs up to
4095). 2048 sparse types registered with 256 populated pools at a million
possible entities required 3,052,552 additional tracked bytes for the pools
and one entity; inactive sparse types had no sparse map allocation.

### Before/after profile (2026-12-22)

Compared commit `57059f1` against this change, GCC 16.2.1 `-O3 -DNDEBUG`,
logical CPU 1, same `ecs_demo` workload with 1M entities, 3 archetypes,
250k migrations, 62.5k sparse marks, 20 warmups and 120 measured frames.
Five alternating before/after runs; medians across the runs:

| Metric | Before | After |
|---|---:|---:|
| Allocated ECS bytes | 61,756,368 | 57,758,564 |
| Dense update p50/p95 | 1.490/1.747 ms | 1.483/1.704 ms |
| Mixed sparse scan p50/p95 | 2.467/2.669 ms | 2.174/2.367 ms |
| Direct sparse scan p50/p95 | 0.026/0.028 ms | 0.027/0.029 ms |
| `perf` cache-misses:u | 132,324,067 | 125,618,670 |
| L1-dcache-load-misses:u | 87,689,708 | 86,811,884 |
| LLC-load-misses:u | 2,981,936 | 2,689,422 |

Counters cover the whole process including initialization and migrations,
not solely the query loop. No query allocation growth. Dense/pure-sparse
changes are small; mixed runtime and total cache misses declined in this
workload. Timing varies with clock/load; not a universal speedup or FPS.
A separate same-capacity rare-component benchmark (`max_entities=1M`,
`max_components=32`, `max_archetypes=1024`, one entity holding all 32 sparse
values of 4 bytes) measured requested bytes 144,561,640 → 12,441,848 (91.4%
less); peak process RSS 19,460–19,524 → 15,720–15,784 KiB. Linux demand
paging explains why requested bytes and RSS differ. Dense maps can consume
nearly the old index size plus directory overhead if every page is touched;
retain pages for predictable subsequent insertions. Despawn still scales with
populated sparse type count; mixed queries still use random singleton access;
no claim of eliminating all cache misses.


## Interleaved sparse-driven table predicates (V224)

The earlier cursor cached only the previous table's predicate. With
interleaved sparse dense rows, many immutable table signatures were
checked repeatedly. The sparse-driven route does not use either
archetype-iteration counter, so it reuses those counters as two exact
uint32_t masks of checked/matched table IDs. The cache belongs exclusively
to the cursor, and is invalidated by the same structural version as the
query. A repeated last table still takes the existing fast path. Higher
table IDs fall back to the original exact predicate; sparse membership,
result order and singleton column addressing are unchanged. The C++ cursor
header was updated, so rebuild consumers; the V224 x86-64 layout remained
72 bytes (V276 adds inline sparse predicate IDs). The stable language-plugin C ABI does not expose this cursor.

Real 100,000-entity fixture per case: interleaved archetype allocation
and sparse driver membership, one real uint32_t payload, exact row count
and sum checked every iteration. Each 31 timed/5 warmup sample set was
repeated in 13 alternating baseline/candidate process pairs; table below
shows medians of their p50/p95. Query start and actual native column reads
included; world allocation stayed unchanged in every case.

| Workload | Matched rows | V223 p50 / p95 ms | V224 p50 / p95 ms | World bytes |
|---|---:|---:|---:|---:|
| One table, one required archetype term | 100,000 | 1.253 / 1.470 | 1.285 / 1.577 | 4,001,324 |
| 8 interleaved tables, 4 terms | 50,000 | 2.806 / 3.112 | 0.741 / 0.856 | 4,375,760 |
| 32 interleaved tables, 32 terms | 50,000 | 25.124 / 30.246 | 1.499 / 1.693 | 4,395,840 |
| 128 interleaved tables, 32 terms (fallback included) | 50,000 | 24.672 / 27.855 | 18.927 / 21.822 | 4,443,264 |
| Pure sparse dense batch | 100,000 | 0.011 / 0.011 | 0.010 / 0.011 | 4,380,096 |

No query allocation in any configuration, sizeof(EcsQuery) 72 in both
builds. Interleaved workloads improve substantially, with a small measured
single-table regression (p50 +2.6%, p95 +7.3%). These are specific native
query workloads, not a game-frame or 100k fully simulated units claim.

## Structural exchange dependency validation (V261)

`ecs_exchange`, `ecs_reserve_exchange` and `ecs_remove_many` reject a
removal if a retained component directly requires one of the removed IDs.
The earlier check traversed the entire registered component catalog, even
for a small entity composition and hundreds of unused mod schemas.
It now walks the entity's actual archetype signature and the existing
active sparse-pool index. A sparse candidate must own the exact generation
of the current entity. The shared internal lookup implements the same
generation-qualified row admission used by `ecs_has` and `ecs_get`.
Inactive pools, unrelated entities, and components themselves being
removed cannot constrain the proposed transaction. Required insertion
semantics, complete preflight, failure/rollback, structural lock and
borrow invalidation are unchanged. No new registry, per-entity bytes,
allocation, public type or ABI.

Actual structural workload:
`examples/ecs/exchange_demo.cpp` uses 100,000 native ECS handles,
real sparse-to-archetype and reverse exchanges, retained dense/sparse guards,
an unrelated entity with an active guard, and optional additional active
foreign pools. Every sample performs 200,000 exchanges, checks every
entity's payload/state/guard after each wave, verifies exact foreign
membership, count, checksum and reserved world bytes. The registered
catalog includes unused authored requirements. Capacity is pre-reserved;
setup and verification are outside the timed interval. Reproduce:

```sh
cmake -S examples/ecs -B out/ecs-example -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build out/ecs-example --parallel 2
out/ecs-example/veingine_ecs_exchange_demo --entities 100000 --types 4096 --rounds 5
out/ecs-example/veingine_ecs_exchange_demo --entities 100000 --types 1024 --active-sparse 256 --rounds 5
```

Four alternating AB/BA process pairs, pinned Cloud CPU1, GCC14 Release,
five measured and two warmup cycles per case; medians of per-run p50/p95:

| Registered types / additional active foreign pools | Before p50 / p95 (ms) | After p50 / p95 (ms) | Requested world bytes |
|---|---:|---:|---:|
| 6 / 0 | 26.658 / 31.639 | 25.735 / 32.294 | 6,807,952 |
| 64 / 0 | 46.562 / 53.922 | 25.624 / 31.335 | 6,815,284 |
| 1024 / 0 | 350.877 / 414.495 | 24.372 / 27.556 | 6,936,724 |
| 4096 / 0 | 1317.494 / 1421.592 | 23.491 / 27.343 | 7,325,332 |
| 1024 / 256 | 542.964 / 598.514 | 138.194 / 168.003 | 8,192,532 |

All exact checks pass, unchanged allocated world bytes, checksum
5,000,050,000 in each run. The 4096-type inactive-catalog workload has
56.08× lower median time, while the 256 extra active pools case is 3.93×.
The small registry is near parity (p95 slightly higher); the remaining
active-pool scan still scales with active sparse-component count. This
is a structural API benchmark, **not** 100,000 fully simulated game units,
frame rate or a direct hardware cache-miss measurement.

## Bounded actual component projection (V262)

`ecs_entity_components(world, entity, scratch, capacity, max_candidates, &count)`
copies exact world-local component IDs from the current archetype and active
sparse pools, including zero-sized tags. Output order is unspecified;
callers needing canonical ordering sort or map the IDs themselves. No
borrowed column pointer, extra per-entity membership index or allocation.
Generation and world are checked. Candidate budget bounds the dense signature
plus active sparse pools before traversal (independent of how many belong
to this entity). On failure count is zero; scratch is not published.
Checked scheduler scopes decline this broad query without marking a
same-world access violation, so callers must use declared component queries.
The owner-thread read phase is supported; structural mutation must not race
this traversal. This is a trusted native API, not an authorization layer.


## Ordered archetype membership (V294)

Short required lists reuse adjacent dense table matches and otherwise
use the original column lookup. Wide sorted required/excluded sets
can traverse the archetype monotonically rather than repeat a binary
search for each ID. The native technical crossover uses at least eight
terms and roughly one term per eight table columns, profiled with
small and wide archetypes. The wide implementation is kept separate
from the hot narrow lookup body. An absent required sparse ID is
ignored only by the table predicate; the existing actual sparse
membership check still applies. Table IDs contain only archetype
components, so an excluded match rejects on actual table membership.
On begin, one derived dense-predicate flag byte occupies existing cursor
padding; native previous field offsets and cursor88B/batch48B stay exact.
With no dense predicates, the sparse driver bypasses table filtering
without bypassing actual sparse membership or access checks. The wide
intersection skips impossible suffixes. Checked schedule access, version
invalidation, mixed sparse singleton batches, ordering and footprint
are unchanged.

Same-binary optimized native comparison used the pinned V293 query
implementation with renamed entry points and actual final production
library, two independent pinned Cloud cores, sixteen AB/BA samples per
shape. Both worlds have 100k entities/1025 archetypes/4096 registered
components. Wide world allocation 7,348,960 B, small 4,399,840 B,
unchanged; cursor 88 B. Each scan verifies membership, exact ordered
digest and batch counts. These are query timings, not game FPS.

### Wide archetypes (256 common tags)

| Query | Cloud CPU2 median | Cloud CPU4 median |
|---|---:|---:|
| single | 0.175→0.175ms (+0.27%) | 0.188→0.176ms (-6.44%) |
| small_3 | 0.189→0.174ms (-8.40%) | 0.186→0.171ms (-7.96%) |
| small_far | 0.596→0.626ms (+4.98%) | 0.589→0.620ms (+5.41%) |
| dense_65 | 0.763→0.263ms (-65.52%) | 0.759→0.263ms (-65.27%) |
| dense_257 | 2.139→0.479ms (-77.60%) | 2.129→0.478ms (-77.56%) |
| spaced_65 | 0.599→0.245ms (-58.99%) | 0.588→0.237ms (-59.71%) |
| excluded_128 | 1.941→0.182ms (-90.60%) | 1.813→0.176ms (-90.29%) |
| mixed_sparse_small | 1.620→1.452ms (-10.39%) | 1.601→1.463ms (-8.66%) |
| mixed_sparse_wide | 51.490→10.923ms (-78.79%) | 51.334→10.962ms (-78.65%) |
| late_missing | 0.050→0.046ms (-7.82%) | 0.049→0.043ms (-11.63%) |
| many_excluded_sparse | 2.402→0.635ms (-73.56%) | 2.319→0.640ms (-72.40%) |

### Small archetypes (16 common tags)

| Query | Cloud CPU2 median | Cloud CPU4 median |
|---|---:|---:|
| single | 0.159→0.148ms (-6.60%) | 0.151→0.144ms (-4.63%) |
| small_3 | 0.163→0.151ms (-7.26%) | 0.162→0.149ms (-7.89%) |
| small_far | 0.593→0.617ms (+3.98%) | 0.563→0.597ms (+6.14%) |
| dense_9 | 0.159→0.133ms (-16.70%) | 0.163→0.133ms (-18.78%) |
| dense_17 | 0.169→0.111ms (-34.43%) | 0.163→0.109ms (-33.60%) |
| spaced_9 | 0.127→0.104ms (-17.99%) | 0.128→0.102ms (-20.16%) |
| excluded_128 | 1.122→0.158ms (-85.90%) | 1.056→0.159ms (-84.91%) |
| mixed_sparse_small | 1.262→1.221ms (-3.21%) | 1.304→1.209ms (-7.31%) |
| mixed_sparse_wide | 2.354→1.278ms (-45.70%) | 2.342→1.333ms (-43.07%) |
| late_missing | 0.020→0.018ms (-6.19%) | 0.020→0.018ms (-11.67%) |
| many_excluded_sparse | 1.460→0.577ms (-60.47%) | 1.456→0.576ms (-60.42%) |

### Pure sparse predicates (actual 4096 driver rows in 100k-entity world)

Twelve interleaved old/final/suffix-only samples per case on each pinned
Cloud core, same native world and exact trace. The table shows old/final.

| Query | Cloud CPU2 median | Cloud CPU4 median |
|---|---:|---:|
| required2 | 0.157→0.126ms (-19.51%) | 0.159→0.134ms (-15.63%) |
| required8 | 0.229→0.197ms (-14.02%) | 0.249→0.215ms (-13.38%) |
| required16 | 0.352→0.287ms (-18.37%) | 0.364→0.310ms (-14.99%) |
| required32 | 0.591→0.506ms (-14.25%) | 0.663→0.520ms (-21.54%) |
| required64 | 1.112→0.918ms (-17.43%) | 1.149→0.939ms (-18.27%) |
| required1_excluded32 | 0.120→0.015ms (-87.16%) | 0.130→0.016ms (-88.08%) |

An initial trial regressed sparse-only broad exclusions; it was rejected
in favor of the dense-predicate flag and suffix correction. Some narrow
far-term cases are slower (reported above); no universal acceleration
claim. Native previous field offsets verified against the pinned header.
Selection does not change sparse drivers, predicate order or column semantics.
