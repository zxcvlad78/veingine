# Hybrid ECS: sparse sets + archetype tables

Independent module: `modules/ecs`, target `veingine::ecs`. Pure C-style
C++20, POD byte storage, no gameplay dependencies. A single owner thread
operates a world. No component inheritance, virtual dispatch, or semantic
component types.

## Storage and lifetime

- A world has explicit entity, component and archetype capacities. Current
  component signatures are one 64-bit bitset; `max_components` is configurable
  from 1 through 64. No hidden limits. An empty archetype consumes one slot.
- Generational `EcsEntity{index,generation}` handles are world-local. Despawn
  invalidates the handle; slot reuse increments generation; an exhausted
  generation retires the slot instead of wrapping. Do not mix handles across
  worlds or use any ECS handles/views after destruction.
- Component registration accepts byte size, power-of-two alignment and
  archetype/sparse storage choice. Zero-sized tags require alignment 1.
  Components are trivially copyable POD; no constructors/destructors are run.
  Strides are size rounded up to alignment. Data starts zeroed on spawn/add
  unless caller supplies initial bytes. Input and output buffers must be owned
  by the caller, not borrowed from ECS storage during structural mutation.
- Archetype tables are dense SoA arrays of entities and per-component
  columns. A signature hash indexes tables; a dense slot-to-location array
  maps each live entity to its current table/row. Changing an archetype
  component migrates only one row, preserving common components, and
  swap-removes the source row while repairing its moved entity location.
- Each sparse component has its own dense entity array, aligned dense value
  array and sparse entity-index-to-row map. Adding/removing it does not migrate
  the entity's table. Swap-remove repairs the sparse map. Tags have no value
  allocation; `ecs_has` still reports membership.
- Archetype signatures and allocated capacity are retained when empty;
  reserve before hot loops. Table growth allocates complete replacement
  storage before publication. Failed reserve, spawn or migration leaves the
  previous world, data and query versions intact. Adding/removing table
  components can fail if it would create another archetype beyond the cap.
  Sparse maps consume one uint32 index per configured entity per sparse
  component. `ecs_stats` reports requested live allocation sizes, excluding
  malloc implementation overhead and caller buffers.

## API and queries

```cpp
struct Position { float x, y, z; };
struct Velocity { float x, y, z; };
EcsWorld *w = ecs_create({10000, 32, 128});
EcsComponent p, v;
ecs_register(w, {sizeof(Position), alignof(Position), ECS_ARCHETYPE}, &p);
ecs_register(w, {sizeof(Velocity), alignof(Velocity), ECS_ARCHETYPE}, &v);
EcsMask mask = ecs_bit(p) | ecs_bit(v);
ecs_reserve(w, mask, 1000);
EcsEntity e{};
ecs_spawn(w, mask, &e);
Velocity velocity{1, 0, 0};
ecs_set(w, e, v, &velocity);
EcsQuery q{};
if (ecs_query_begin(w, mask, 0, &q) == ECS_OK) {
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
bulk population of a table mask without per-entity allocations. A query
specifies required and excluded bitsets and allocates no heap memory:

- Archetype-only matches return whole contiguous table batches.
- A pure query requiring exactly one sparse component without exclusions
  returns its contiguous dense sparse pool, including tag entity lists.
  Only that component's data column is directly available from the batch;
  use entity handles to look up other storage.
- Mixed required sparse queries iterate the smallest required sparse pool
  and test remaining components; matching entities are singleton table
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
cross-world handle validation, component lifecycle callbacks, or unbounded
component signatures. Native code must not hold or mutate a borrowed span
across a structural operation.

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
rollback, query filter/column correctness and invalidation, and 20,000
deterministic random operations checked against an independent entity model.

The optimized direct benchmark (GCC, -O2, logical CPU 1, 5 warmup rounds and
31 samples per run) updated 50,000 rows of two Vec3 table columns, 5,000 mixed
sparse rows, and 5,000 contiguous values in a sparse Vec3 pool. Three repeated
runs on the current Arch workstation gave:

| Path | p50 | p95 |
|---|---:|---:|
| Dense archetype columns | 0.046 ms | 0.047–0.050 ms |
| Mixed sparse + table | 0.069–0.070 ms | 0.073–0.077 ms |
| Dense sparse-only pool | 0.002 ms | 0.002–0.003 ms |

Requested ECS allocation was 2,705,832 bytes before and after querying;
benchmark process peak RSS 6,720–6,800 KiB including binary/caller buffers.
These are workload-specific microbenchmarks, not FPS or universal performance.
