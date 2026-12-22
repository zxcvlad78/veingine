# Spatial grid

`veingine::spatial` is a standalone bounded XZ point-index module. It has no dependency on ECS or gameplay. A caller gathers only opaque keys and world positions from its authoritative ECS, builds an immutable snapshot, then uses local queries in simultaneous read-only job ranges. It is not a second entity store and does not apply gameplay/physics decisions.

- `grid_create` takes world min, cell size, rows, columns and explicit point capacity. Preallocates one sorted point array, cell offsets and reusable counts/cursors. Half-open map bounds; finite inputs and checked allocation products. `grid_stats` returns requested persistent bytes.
- `grid_rebuild` is O(cells+points). It validates all input first; rejected capacity/invalid input preserves the old valid snapshot. Stable row-major cell order, stable input order within a cell, no allocation in rebuild/query. Owner-thread mutation only; concurrent readers must finish before rebuild or destroy.
- `grid_query_radius` searches only intersected rows and local candidate spans, uses exact closed-circle distance in double precision, returns total matches and actual writes; capacity zero is a count-only query. Duplicate opaque keys intentionally remain distinct entries. `grid_visit_radius` allows no-copy visits and early stop. Worst case dense crowds necessarily have many matches; don't treat this as guaranteed constant-time for arbitrary distribution. Callers with fixed maximum-neighbor buffers must handle limit rather than silently ignore matches.
- `Veinbash` uses the index to test actor spawn and swept trajectories against immutable snapshots, not to change arbitrary entity data. Route calculation and game collision resolution are game responsibilities.

```sh
cmake -S modules/spatial -B /tmp/vein-spatial -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-Werror
cmake --build /tmp/vein-spatial -j2
ctest --test-dir /tmp/vein-spatial --output-on-failure
taskset -c 1 /tmp/vein-spatial/veingine_spatial_test --benchmark 100000 100000 256 2
```

Single-core reference on user's Arch machine, GCC Release, 100000 moving points, 256×256 cells, 100000 radius-2 all-hit visitor queries, 2.071 million exact hits in last sample: rebuild p50/p95 1.263/1.306 ms; all query p50/p95 30.508/31.213 ms; requested storage 2,124,372 bytes. Twelve samples plus two warmups, spatial oracle checked. This is a synthetic workload, not FPS. In the actual game, early-stop queries and parallel ranges have different costs.
