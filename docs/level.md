# Level documents

The level module owns authored entity IDs and their document-local editing
history. Component values belong to the document's ECS world, not a second
object graph. Custom immutable schemas are supplied by the caller and must
outlive the document including undo, redo and load. A stable authored ID is
not an ECS generation-qualified handle; resolve again when the document world
changes. Runtime-only components and entities may coexist within explicit
runtime capacity but do not become authored data.

The public API is in [document.hpp](../modules/level/include/veingine/level/document.hpp).
Use document editing operations for authored writes; borrowed native access is
for reading/extraction and separately registered runtime components. Preview
lifetime and history tokens are document-owned.

## Persistence contract

- V3 writes the portable shared Schema field codec and per-schema signature.
  Object records use increasing stable object IDs and each record writes its
  present authored schemas in document schema order, with stable keys. Native
  padding, handles and runtime-only components are excluded. Parent is adapted
  to a stable authored ID, not serialized as native ECS storage.
- The writer validates all required authored membership and native schema
  values. A failed save does not replace an existing destination.
  `document_save_new` publishes only if the destination does not exist.
- Loading checks and creates a staging world before replacing the current
  world, resolving stable parents and custom schemas by key. Legacy V1/V2
  files retain their compatible reader path; saves produce V3.
- Document and runtime ECS calls are owner-thread-only. Save requires coherent
  membership and values; it does not create an independent snapshot of a
  concurrently mutating world.

## Bounded actual membership encoding (V264)

The writer's existing per-operation codec preplans wire layout and signature.
It now also preplans each schema's world-local component ID. For catalogs
larger than 16 entries, a transient sorted pointer index can resolve actual
ECS component IDs to existing authored codec entries. It never replaces
Schema or stores a second authoritative component registry. The reader's
stable-key index remains unchanged.

For each authored object, the existing ECS bounded membership projection
collects actual dense and active sparse IDs. The writer discards unreflected
runtime IDs and inserts authored ordinals into the same bounded row buffer
using the shared allocation-free `algorithm::insert_sorted_u32`. The output
order and component encoding function are the same as the legacy authored
scan. Required membership is counted against the prevalidated schema list.
The shared insertion primitive is also used by live ECSDB encoding.

The row buffer is 64 uint32 ordinals (256 B), with projection output capped
at one quarter of schema count and candidate traversal capped at half.
These are performance budgets, not schema/entity limits. Small catalogs,
large actual compositions, expensive foreign active pools, checked scheduler
scope or an unavailable optional writer index use ordinary declared component
queries. The fallback caches up to 64 actual authored ordinals in file order
during required-membership validation; wider rows use the original second
scan. Required-schema and payload rejection remain atomic at file publication.

Cloud x86-64 measured `CodecEntry` remains 40 B, transient `Codec` 128→136 B.
The additional pointer index for 4096 custom + 4 builtins is 32,800 B per
save, not per entity or resident world. Requested ECS storage is unchanged,
no per-row heap allocation and no format/version change.

## Actual save benchmark

```sh
cmake -S examples/level -B /tmp/vein-level-example -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-level-example -j2
/tmp/vein-level-example/veingine_level_save_demo 4096 100000 0
```

Arguments: custom schema count, authored object count, foreign active
runtime sparse pools, optional dense case flag (0/1). A fixture uses real
document add, component/property operations, scene hierarchy, atomic file
save, complete load and exact roundtrip verification. Actual authored
payloads, parent IDs, mesh, runtime-only exclusion, file size/digest and
requested world bytes are checked. Timing includes atomic file I/O and
synchronization on the Cloud filesystem, not just a synthetic membership
loop. Three paired AB/BA process runs (GCC14 Release, CPU1, one warmup and
three timed saves each), median per-run p50/p95:

| Custom schemas / objects / foreign active / dense | p50 before → after (ms) | p95 before → after (ms) |
|---|---:|---:|
| 0 / 10k / 0 / no | 9.770 → 9.268 | 10.094 → 9.572 |
| 64 / 10k / 0 / no | 19.785 → 14.367 | 22.400 → 15.919 |
| 1024 / 10k / 0 / no | 117.185 → 13.677 | 121.147 → 15.104 |
| 4096 / 10k / 0 / no | 477.497 → 13.205 | 514.134 → 13.709 |
| 64 / 10k / 256 / no | 22.877 → 14.975 | 28.248 → 15.531 |
| 1024 / 10k / 256 / no | 125.908 → 21.042 | 134.168 → 23.961 |
| 96 / 10k / 0 / yes | 165.305 → 150.912 | 206.509 → 156.084 |
| 4096 / 100k / 0 / no | 4804.276 → 137.744 | 4953.498 → 142.351 |

All paired runs preserve file sizes/digests, decoded authored values and
requested world bytes. The 100k / 4096 case writes 38,450,024 B, FNV-1a
digest 6f0b5779b88f43d6, world 56,805,196 B. Dense case writes real
36,570,024 B (96 custom components on each of 10k objects).

A separate instrumented build of the actual save writer measured the
membership preflight and the remaining component-write loop (the latter
includes the old second membership scan; it is not pure I/O). At 10k /
4096, median timed membership 240.902→1.764 ms, component write and any
second scan 271.696→10.125 ms. At 0 custom membership 0.486→0.606 ms,
remaining loop 8.207→7.487 ms; trivial row clock instrumentation costs
time too. At 96 dense membership 12.917→11.660 ms, remaining loop
137.515→119.050 ms. At 64 +256 foreign membership 3.885→3.296 ms,
remaining loop 12.875→10.208 ms. File sync/setup are outside these
instrumented phases. Full wall timings above are uninstrumented.

A shared heap sort variant was also tried; its observed 64-schema p50
was worse than bounded insertion, so the common sorted insertion
primitive was extracted and rechecked instead. This is measured
serialization improvement, not full game FPS, WAN throughput, cache
hardware counters, or Windows/macOS native verification.
